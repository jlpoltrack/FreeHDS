// FreeHDS firmware update over USB through the scope's loader (fw/update.ts), and FreeHDS's FPGA image to the running
// firmware, which installs it by itself (fw/fpga.ts; FreeHDS docs/web-flasher.md). Its own WebUSB connection to the
// scope's vendor interface; nothing else on the page uses the scope.
import { Cpu, FileUp, Loader2, X } from 'lucide-react';
import { create } from 'zustand';
import { firmwareMap, fpgaPackage, isFpgaFile, sendAll, sortFiles, type Installed } from '../fw/fpga';
import { crc32, hex8, vectorsOk } from '../fw/update';
import { pickScope, usbAvailable, usbOpener } from '../fw/webusb';
import { Btn } from '../ui';

type Picked = { name: string; data: Uint8Array; crc: string; sha: string; what: string };
type Phase = 'pick' | 'running' | 'done' | 'failed';
type FwState = {
  open: boolean; files: Picked[]; phase: Phase; log: string[]; pct: number; stage: string; watching: boolean; stop: boolean;
  part: 'firmware' | 'image'; version: string; image: Installed | null;
};

const idle = { phase: 'pick' as Phase, log: [], pct: 0, stage: '', watching: false, stop: false, version: '', image: null };
// Its own store, as the SWD dialog's: the landing page opens it (openFwUpdate)
export const useFwUpdate = create<FwState>(() => ({ open: false, files: [], part: 'firmware', ...idle }));
export const openFwUpdate = () => useFwUpdate.setState({ open: true });
const put = (s: Partial<FwState>) => useFwUpdate.setState(s);
const reset = () => put({ open: false, ...idle });

async function sha256(b: Uint8Array) {
  const d = new Uint8Array(await crypto.subtle.digest('SHA-256', b as Uint8Array<ArrayBuffer>));
  return Array.from(d, (x) => x.toString(16).padStart(2, '0')).join('');
}

// What a picked file is, by its contents
function describe(d: Uint8Array): string {
  if (isFpgaFile(d)) {
    try {
      const p = fpgaPackage(d);
      return `FPGA image, BUILD ${hex8(p.build)}, register map ${p.version}`;
    } catch (e) {
      return (e as Error).message;
    }
  }
  if (!vectorsOk(d)) return 'not a main image (app.bin): install.bin is for the first install with a probe';
  const map = firmwareMap(d);
  return `firmware (app.bin)${map === null ? ', takes no FPGA image' : `, FPGA register map ${map}`}`;
}

// Why the picked files can't go (null if they can)
function refusal(files: Picked[]): string | null {
  if (!files.length) return 'Choose a file';
  const app = files.find((f) => !isFpgaFile(f.data));
  if (app && !vectorsOk(app.data)) return `${app.name}: not a main image (app.bin). install.bin is for the first install with a probe.`;
  try {
    sortFiles(files.map((f) => f.data));
    return null;
  } catch (e) {
    return (e as Error).message;
  }
}

export function FwUpdateDialog() {
  const { open, files, phase, log, pct, stage, watching, part, version, image } = useFwUpdate();
  if (!open) return null;
  const busy = phase === 'running';
  const close = () => { if (!busy) reset(); };
  const say = (t: string) => put({ log: [...useFwUpdate.getState().log, t] });

  const choose = async (list: FileList | null) => {
    if (!list?.length) return;
    const picked = await Promise.all(Array.from(list).slice(0, 2).map(async (f) => {
      const data = new Uint8Array(await f.arrayBuffer());
      return { name: f.name, data, crc: hex8(crc32(data)), sha: await sha256(data), what: describe(data) };
    }));
    put({ files: picked, ...idle });
  };

  const run = async () => {
    let dev: USBDevice;
    try {
      dev = await pickScope(); // the user gesture: before anything awaits
    } catch {
      return; // chooser closed
    }
    put({ ...idle, phase: 'running', part: files.some((f) => !isFpgaFile(f.data)) ? 'firmware' : 'image' });
    try {
      const res = await sendAll(files.map((f) => f.data), usbOpener(navigator.usb!, dev.serialNumber), {
        log: say,
        progress: (d, t) => put({ pct: Math.floor((d * 100) / t) }),
        stage: (s) => put({ stage: s, pct: 0, watching: /^(Waiting for the scope to start|The scope installs)/.test(s) }),
        stopped: () => useFwUpdate.getState().stop,
        firmware: (idn) => put({ part: 'image', version: idn.split(',')[3] ?? '' }),
      });
      put({ phase: 'done', watching: false, version: res.idn?.split(',')[3] ?? '', image: res.image });
    } catch (e) {
      say(`failed: ${(e as Error).message}`);
      put({ phase: 'failed', watching: false });
    }
  };

  const why = refusal(files);
  const hasApp = files.some((f) => !isFpgaFile(f.data));
  return (
    <div className="fixed inset-0 z-40 flex items-center justify-center bg-black/60 p-4" onClick={close}>
      <div className="w-full max-w-2xl rounded-lg border border-border bg-panel p-5" onClick={(e) => e.stopPropagation()} role="dialog" aria-labelledby="fwu-title">
        <div className="mb-3 flex items-center justify-between">
          <h2 id="fwu-title" className="flex items-center gap-2 text-sm font-semibold"><Cpu size={16} /> Update FreeHDS over USB</h2>
          <button aria-label="Close" onClick={close} disabled={busy} className="text-muted hover:text-fg disabled:opacity-40"><X size={16} /></button>
        </div>
        {!usbAvailable() ? (
          <p className="text-sm">This needs WebUSB: use Chrome or Edge on a desktop computer.</p>
        ) : (
          <>
            <p className="text-sm text-muted">
              Pick <b className="text-fg">app.bin</b>, the <b className="text-fg">FPGA image</b>, or both (two files at once) from
              the same FreeHDS release. The firmware goes first: the scope switches to its loader, takes it, checks it and starts it.
              If anything stops that, the loader stays in charge (Play/Pause light blinking red and green): just run it again.
              The FPGA image then goes to the running firmware, which keeps it and installs it by itself in a minute or two:
              this page shows how far it is. <b className="text-fg">Leave the scope on</b> and the USB cable in until it says
              done. The first time, the browser asks once to let this page use the scope's USB.
            </p>
            <label className="mt-4 flex cursor-pointer items-center gap-2 rounded-md border border-dashed border-border p-3 text-sm hover:border-accent">
              <FileUp size={16} className="shrink-0 text-accent" />
              <span className="truncate">{files.length ? files.map((f) => f.name).join(', ') : 'Choose app.bin, the FPGA image, or both…'}</span>
              <input type="file" accept=".bin,.fpga" multiple className="hidden" disabled={busy} onChange={(e) => void choose(e.target.files)} />
            </label>
            {files.map((f) => (
              <dl key={f.name} className="mt-3 grid grid-cols-[auto_1fr] gap-x-3 gap-y-1 font-mono text-xs">
                <dt className="text-muted">File</dt><dd className="truncate">{f.name}: {f.what}</dd>
                <dt className="text-muted">Size</dt><dd>{f.data.length.toLocaleString()} bytes</dd>
                <dt className="text-muted">CRC-32</dt><dd>{f.crc}</dd>
                <dt className="text-muted">SHA-256</dt><dd className="overflow-x-auto whitespace-nowrap">{f.sha}</dd>
              </dl>
            ))}
            {files.length > 0 && why && <p className="mt-3 text-sm text-amber">{why}</p>}
            {phase !== 'pick' && (
              <div className="mt-4">
                {stage && <p className="mb-1 text-sm">{stage}</p>}
                <div className="h-2 overflow-hidden rounded bg-canvas"><div className="h-full bg-accent transition-[width]" style={{ width: `${pct}%` }} /></div>
                <div className="mt-2 max-h-40 overflow-auto font-mono text-xs leading-5">
                  {log.map((l, i) => <div key={i} className="whitespace-nowrap">{l}</div>)}
                </div>
              </div>
            )}
            {phase === 'done' && (
              <div className="mt-3 space-y-1 text-sm">
                {hasApp && <p className="font-semibold text-success">Done: FreeHDS {version || '(new version)'} is running.</p>}
                {image && <p className={image.done ? 'font-semibold text-success' : 'text-amber'}>FPGA image: {image.text}</p>}
              </div>
            )}
            {phase === 'failed' && (
              <p className="mt-3 text-sm text-amber">
                {part === 'firmware'
                  ? 'The update did not finish. The scope stays in its loader until an update succeeds: run it again.'
                  : `${hasApp ? `The firmware update is done: FreeHDS ${version || '(new version)'} runs. ` : ''}The FPGA image was not stored. The scope keeps nothing of a transfer cut short and goes on with the FPGA image it has: run it again (the FPGA image alone is enough).`}
              </p>
            )}
            <div className="mt-4 flex justify-end gap-2">
              {phase === 'done' ? (
                <Btn onClick={close}>Close</Btn>
              ) : watching ? (
                <Btn onClick={() => put({ stop: true })}>Stop watching (the scope goes on)</Btn>
              ) : (
                <>
                  <Btn onClick={close} disabled={busy}>Cancel</Btn>
                  <Btn tone="accent" onClick={() => void run()} disabled={!!why || busy}>
                    {busy ? <><Loader2 size={13} className="animate-spin" /> Updating…</> : phase === 'failed' ? 'Try again' : 'Update'}
                  </Btn>
                </>
              )}
            </div>
          </>
        )}
      </div>
    </div>
  );
}
