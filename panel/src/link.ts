// SCPI over a byte pipe: Web Serial (ported from openosc-probe, verified on ZT703S / OpenOSC 0.21.4) or the
// Wireless Module's Wi-Fi / Bluetooth (transports.ts).
// The firmware answers one command at a time from a 256-byte reply buffer, so everything
// goes through one FIFO chain. Replies are text lines or IEEE 488.2 `#<n><len>` blocks.

import type { LinkKind } from './device';

const enc = new TextEncoder();
const dec = new TextDecoder();
export const sleep = (ms: number) => new Promise((r) => setTimeout(r, ms));

const IN_FLIGHT = 4; // the firmware parser's queue (scpi/parser.cpp)
// Wireless: this many failed resyncs in a row (≥ ~17 s without an answer; module stalls last ≤ 6 s) close the
// link, so the panel reconnects (onClose). A half-open WebSocket otherwise stays "connected" until TCP gives up.
// USB never: a busy meter (Auto, CONF) is silent too, and an unplugged cable closes the port by itself.
const DEAD_SYNCS = 4;

// OpenOSC's ZOYI (0483:572A) and FreeHDS's HDS25S (pid.codes 1209:0002, Hardware-FreeHDS src/usb.h).
export const USB_IDS = [{ usbVendorId: 0x0483, usbProductId: 0x572a }, { usbVendorId: 0x1209, usbProductId: 0x0002 }];
// *IDN?'s maker field: OpenOSC, or FreeHDS (OpenScopemeter until 2026-12-01, OpenHDS until 2026-12-04; a unit not yet
// updated still says it).
export const OPEN_FW = /^(OpenOSC|FreeHDS|OpenHDS|OpenScopemeter),/;
export const isOpenHds = (idn: string) => /^(FreeHDS|OpenHDS|OpenScopemeter),/.test(idn);

// The panel's link never touches firmware (owner rule): nothing reaches MMEMory:UPLoad (image upload) or
// SYSTem:RECovery (restart into Recovery, install). FreeHDS's updater (fw/) has its own WebUSB connection. Headers resolve as the firmware parser builds them
// (scpi/parser.cpp decode): after `;`, a header without a leading ':' continues the previous one's path.
// FreeHDS: SYSTem:LOADer hands the scope to its update loader (Hardware-FreeHDS docs/loader-and-updates.md).
const BLOCKED = [['MMEMory', 'UPLoad'], ['SYSTem', 'RECovery'], ['SYSTem', 'LOADer']];

// One SCPI word (scpi/header.cpp): any length from the short form (the capitals) to the long one, any case.
function isWord(actual: string, pattern: string) {
  const short = pattern.replace(/[a-z]+$/, '').length;
  return actual.length >= short && actual.length <= pattern.length && pattern.toUpperCase().startsWith(actual.toUpperCase());
}

// ponytail: an unterminated quote splits as if closed, so it can only over-block, never let one through.
const commandsOf = (line: string) => line.match(/(?:"[^"]*"|'[^']*'|[^;"'])+/g) ?? [];

// The parser drops every \r outside quotes (scpi/parser.cpp feed): `SYST:\rREC` runs SYST:REC.
export function blockedHeader(line: string): boolean {
  for (const text of line.replace(/\r/g, '').split('\n')) {
    let path = '';
    for (const part of commandsOf(text)) {
      const command = part.trim();
      const root = command.startsWith(':');
      const own = command.slice(root ? 1 : 0).split(/[ \t]/, 1)[0].replace(/\?$/, '');
      if (own.startsWith('*')) continue; // common commands neither use nor set the path
      const header = (root ? '' : path) + own;
      path = header.slice(0, header.lastIndexOf(':') + 1);
      const [a = '', b = ''] = header.split(':');
      if (BLOCKED.some(([p, q]) => isWord(a, p) && isWord(b, q))) return true;
    }
  }
  return false;
}

export type Reply = { text?: string; bin?: Uint8Array };

// A byte pipe to the instrument. The one Link reads and writes it; nothing else may.
export type Transport = {
  kind: LinkKind;
  readable: ReadableStream<Uint8Array>;
  writable: WritableStream<Uint8Array>;
  close: () => Promise<void> | void;
};
// `each`: called with every reply as it arrives (queued queries draw before the batch ends); it must not throw.
export type Run = (lines: string[], timeout?: number, each?: (r: Reply) => void) => Promise<Reply[]>;

export class Link {
  port: SerialPort | null = null; // USB only: the reconnect looks for this port's successor
  kind: LinkKind = 'usb';
  closed = true;
  opens = 0; // one per open: a long operation tells its own connection from a later one
  private buf = new Uint8Array(1 << 20);
  private received = 0; // bytes ever pushed: a reply still arriving restarts its timeout
  private head = 0;
  private tail = 0;
  private waiter: (() => void) | null = null;
  private chain: Promise<unknown> = Promise.resolve();
  private mark = 0; // sync's last *ESE mark
  private failedSyncs = 0; // in a row: while > 0 the stream may still hold late replies, so a batch resyncs first
  private reader: ReadableStreamDefaultReader<Uint8Array> | null = null;
  private writer: WritableStreamDefaultWriter<Uint8Array> | null = null;
  private transport: Transport | null = null;
  onClose: (() => void) | null = null;
  // Queries this firmware doesn't have (FreeHDS: openhds.ts), answered NAN here: never sent, so the device's
  // error queue, which other clients share, never sees their -113.
  unanswered = new Set<string>();
  private pumpDone: Promise<void> = Promise.resolve();

  async open(port: SerialPort) {
    // Baud is ignored by the device. Never touch DTR: a DTR change resets the SCPI session.
    await port.open({ baudRate: 115200, bufferSize: 65536 });
    this.attach({ kind: 'usb', readable: port.readable!, writable: port.writable!, close: () => port.close() });
    this.port = port;
  }

  openTransport(t: Transport) {
    this.attach(t);
    this.port = null;
  }

  private attach(t: Transport) {
    this.transport = t;
    this.kind = t.kind;
    this.writer = t.writable.getWriter();
    this.head = this.tail = 0;
    this.failedSyncs = 0;
    this.closed = false;
    this.opens++;
    this.pumpDone = this.pump(t.readable);
  }

  private async pump(readable: ReadableStream<Uint8Array>) {
    const r = (this.reader = readable.getReader());
    try {
      for (;;) {
        const { value, done } = await r.read();
        if (done) break;
        this.push(value);
      }
    } catch {
      /* device lost (mode switch, unplug): handled by onClose */
    } finally {
      this.closed = true;
      try { r.releaseLock(); } catch { /* already released */ }
      this.waiter?.();
      this.onClose?.();
    }
  }

  push(chunk: Uint8Array) {
    if (this.tail + chunk.length > this.buf.length) {
      this.buf.copyWithin(0, this.head, this.tail);
      this.tail -= this.head;
      this.head = 0;
      if (this.tail + chunk.length > this.buf.length) {
        const b = new Uint8Array(Math.max(this.buf.length * 2, this.tail + chunk.length));
        b.set(this.buf.subarray(0, this.tail));
        this.buf = b;
      }
    }
    this.buf.set(chunk, this.tail);
    this.tail += chunk.length;
    this.received += chunk.length;
    this.waiter?.();
  }

  // FreeHDS's BLE bridge carries binary replies as "B64 <base64>" lines (Hardware-FreeHDS docs/scpi.md): set at connect.
  b64 = false;

  take(): Reply | null {
    const b = this.buf, h = this.head, n = this.tail - h;
    if (n <= 0) return null;
    const block = b[h] === 0x23 ? this.block(h, n) : undefined;
    if (block !== undefined) return block;
    const i = b.subarray(h, this.tail).indexOf(0x0a);
    if (i < 0) return null;
    this.head = h + i + 1;
    const text = dec.decode(b.subarray(h, h + i)).replace(/\r$/, '');
    return this.b64 && text.startsWith('B64 ') ? unB64(text.slice(4)) : { text };
  }

  // The `#<1-9><length digits><bytes>` block at `h`: null while it is still arriving, undefined when no valid
  // header starts there (then it is text). After a resync cleared the buffer mid-transfer, sample bytes can begin
  // with '#': a NaN length once left every later take() answering '' and sync spinning without yielding.
  private block(h: number, n: number): Reply | null | undefined {
    const b = this.buf, d = b[h + 1] - 48;
    if (n < 2) return null;
    if (!(d >= 1 && d <= 9)) return undefined;
    if (n < 2 + d) return null;
    const digits = dec.decode(b.subarray(h + 2, h + 2 + d));
    if (!/^\d+$/.test(digits)) return undefined;
    const end = h + 2 + d + +digits;
    if (this.tail < end + 1) return null;
    this.head = end + 1;
    return { bin: b.slice(h + 2 + d, end) };
  }

  // `timeout` counts from the last byte received, not from the call: a large reply over a slow link (a
  // screenshot over Bluetooth) keeps going while bytes arrive; a silent meter times out as before.
  private next(timeout: number) {
    return new Promise<Reply>((resolve, reject) => {
      let timer: ReturnType<typeof setTimeout>;
      // FreeHDS's BLE bridge sleeps 2 s after the last write and loses a later reply (Auto Setup takes several seconds):
      // an empty line each second while waiting keeps it awake; the scope ignores it (no reply, no error; 2026-12-03).
      const awake = this.b64 && this.kind === 'ble' ? setInterval(() => { void this.send(['']).catch(() => {}); }, 1000) : undefined;
      const done = () => { clearTimeout(timer); clearInterval(awake); this.waiter = null; };
      const arm = () => { timer = setTimeout(() => { done(); reject(new Error('timeout')); }, timeout); };
      let seen = this.received;
      arm();
      this.waiter = () => {
        const r = this.take();
        if (r) { done(); resolve(r); }
        else if (this.closed) { done(); reject(new Error('disconnected')); }
        else if (this.received !== seen) { seen = this.received; clearTimeout(timer); arm(); }
      };
      this.waiter();
    });
  }

  private async send(lines: string[]) {
    if (lines.length) await this.writer!.write(enc.encode(lines.map((l) => l + '\n').join('')));
  }

  // Holds the FIFO chain for the whole of `fn`, so a multi-batch exchange (preamble, then data)
  // can't be interleaved by another caller. Inside `fn` use the `run` it is given: calling
  // link.run/q/texts there would wait for `fn` itself and deadlock.
  // A job runs only on the connection it was queued for: a reconnect meanwhile refuses it.
  tx<T>(fn: (run: Run) => Promise<T>): Promise<T> {
    const opens = this.opens;
    const job = this.chain.then(() => {
      if (this.closed || this.opens !== opens) throw new Error('not connected');
      return fn((lines, timeout, each) => this.batch(lines, timeout, each));
    });
    this.chain = job.catch(() => {});
    return job;
  }

  // Every line containing '?' gets one reply, in order.
  run(lines: string[], timeout = 3000): Promise<Reply[]> {
    return this.tx((run) => run(lines, timeout));
  }

  // Queries don't wait for the previous reply: the firmware dispatches one command a main-loop pass and
  // only once the last reply has gone out, so answers stay in order (scpi/engine.cpp poll). At most
  // IN_FLIGHT lines go out past the last answered query: they all fit its 4-command parser queue, so no
  // line is ever left half-received behind a blocking command (3 s of that resets the parser: -102).
  private async batch(lines: string[], timeout = 3000, each?: (r: Reply) => void): Promise<Reply[]> {
    if (lines.some(blockedHeader)) throw new Error('blocked: firmware commands are disabled in this panel');
    if (lines.some((l) => this.unanswered.has(l))) {
      const sent = await this.batch(lines.filter((l) => !this.unanswered.has(l)), timeout, each);
      const queries = lines.filter((l) => l.includes('?'));
      return queries.map((q) => (this.unanswered.has(q) ? { text: 'NAN' } : sent.shift()!));
    }
    if (this.failedSyncs) await this.resync();
    try {
      return await this.exchange(lines, timeout, each);
    } catch (e) {
      if (!this.closed) { console.warn('[openosc] no reply in time, resync:', lines.join('; ')); await this.resync().catch(() => {}); }
      throw e;
    }
  }

  private async exchange(lines: string[], timeout: number, each?: (r: Reply) => void): Promise<Reply[]> {
    const out: Reply[] = [], queries: number[] = [];
    let answered = -1, chunk: string[] = [];
    const answer = async () => {
      const at = queries.shift()!;
      const r = await this.next(timeout);
      out.push(r);
      answered = at;
      each?.(r);
    };
    for (let i = 0; i < lines.length; i++) {
      if (i - answered > IN_FLIGHT && queries.length) {
        await this.send(chunk);
        chunk = [];
        while (i - answered > IN_FLIGHT && queries.length) await answer();
      }
      chunk.push(lines[i]);
      if (lines[i].includes('?')) queries.push(i);
    }
    await this.send(chunk);
    while (queries.length) await answer();
    return out;
  }

  // A resync that got no answer leaves the stalled batch's replies (and its own *IDN? answers) to land later,
  // each one answering a later query for good (the count still matches, so nothing times out): the next batch
  // resyncs first, and sends nothing until one succeeds. Throws 'timeout' while the meter stays silent.
  private async resync() {
    if (await this.sync(3)) { this.failedSyncs = 0; return; }
    if (++this.failedSyncs >= DEAD_SYNCS && this.kind !== 'usb' && !this.closed) {
      console.warn(`[openosc] no answer through ${DEAD_SYNCS} resyncs: closing the link to reconnect`);
      void this.close();
    }
    throw new Error('timeout');
  }

  // A reply that arrives after its query timed out would answer the next query, and every later
  // one, shifted by one. So: ask *IDN? and skip whatever comes first until the OpenOSC (or FreeHDS) answer.
  // Then a mark of this try's own (*ESE, unused by the panel; OpenOSC 0.20+, FreeHDS has it), sent once an *IDN?
  // answer is in (not with it: the parser's 4-line queue may still hold the failed batch): over a stalled link an
  // earlier try's answer lands late, and taken for this one's it would leave one reply over for good.
  // Returns that answer, or null when it never came.
  private async sync(tries: number): Promise<string | null> {
    for (let i = 0; i < tries && !this.closed; i++) {
      try {
        return await this.syncTry(String((this.mark = (this.mark % 255) + 1)));
      } catch {
        await sleep(400); // let a late reply land, then drop it and any half-received block
        this.head = this.tail = 0;
      }
    }
    return null;
  }

  // Throws when 1 s passes with no answer (from the send, then from the mark's send).
  private async syncTry(mark: string): Promise<string> {
    await this.send(['*IDN?']);
    let idn: string | null = null, end = performance.now() + 1000;
    for (let marked = false; ;) {
      const r = await this.next(Math.max(1, end - performance.now()));
      if (idn && r.text === mark) return idn;
      idn = r.text && OPEN_FW.test(r.text) ? r.text : null;
      if (!idn || marked) continue;
      marked = true;
      end = performance.now() + 1000;
      await this.send([`*ESE ${mark}`, '*ESE?']);
    }
  }

  // Handshake after open: the first query after enumeration may be lost, and after a page reload
  // the device can still be answering the previous session.
  identify(tries = 10) {
    return this.tx(() => this.sync(tries));
  }

  async q(cmd: string, timeout?: number) {
    const [r] = await this.run([cmd], timeout);
    return r.text ?? '';
  }

  async texts(lines: string[], timeout?: number) {
    return (await this.run(lines, timeout)).map((r) => r.text ?? '');
  }

  async close() {
    this.closed = true;
    try { await this.reader?.cancel(); } catch { /* gone */ }
    await this.pumpDone; // port.close() fails while the read loop still holds the stream lock
    try { this.writer?.releaseLock(); } catch { /* gone */ }
    try { await this.transport?.close(); } catch (e) { console.warn('[openosc] link close failed', e); }
  }
}

export const matches = (p: SerialPort) => {
  const i = p.getInfo();
  return USB_IDS.some((u) => i.usbVendorId === u.usbVendorId && i.usbProductId === u.usbProductId);
};

// The bytes USB would have sent: an IEEE block's data, or a raw reply (DISP:DATA? PNG) as it is.
export function unB64(b64: string): Reply {
  const raw = atob(b64.trim()), bytes = new Uint8Array(raw.length);
  for (let i = 0; i < raw.length; i++) bytes[i] = raw.charCodeAt(i);
  if (bytes[0] !== 0x23) return { bin: bytes };
  const d = bytes[1] - 48, len = +dec.decode(bytes.subarray(2, 2 + d));
  return { bin: bytes.slice(2 + d, 2 + d + len) };
}
