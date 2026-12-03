// The device's data files over MMEM (firmware docs/SCPI_DESKTOP.md, scpi/system.cpp), read-only: the
// panel offers no delete and no upload (owner rule). MMEM reaches only these folders (else -257).
import { download, link } from './core';

export const FOLDERS = ['SCREENSHOTS', 'LOGS', 'CAPTURES', 'DECODE', 'FRA'] as const;
export type Folder = (typeof FOLDERS)[number];
export type DeviceFile = { name: string; bytes: number };

// Every read still running: closeFiles waits for them before the live loop may use the link again.
let pending: Promise<unknown> = Promise.resolve();
function tracked<T>(job: Promise<T>): Promise<T> {
  pending = Promise.allSettled([pending, job]);
  return job;
}
export const filesIdle = () => pending;

// A refused query answers NAN and queues its code: read it, so it names the reason and isn't left for
// a later SYST:ERR? (a toast) to find.
async function refusal(reply: string) {
  const err = await link.q('SYST:ERR?').catch(() => '');
  if (err.startsWith('-221')) return 'in use on the device (its Waveforms menu, or Clear waveforms running)';
  return err || reply || 'no reply';
}

// MMEM:CAT? "F",start → total,count,"name",bytes… (FAT names hold no '"'). A name too long for one
// reply gives a page of none and queues -223: skip it with start + 1.
export const listFolder = (folder: Folder) => tracked(list(folder));

async function list(folder: Folder): Promise<{ files: DeviceFile[]; skipped: number }> {
  const files: DeviceFile[] = [];
  let skipped = 0;
  for (let start = 0, total = 1; start < total;) {
    const reply = await link.q(`MMEM:CAT? "${folder}",${start}`);
    const [t, count] = reply.split(',', 2).map(Number);
    if (!Number.isInteger(t) || !Number.isInteger(count)) throw new Error(await refusal(reply));
    total = t;
    for (const [, name, bytes] of reply.matchAll(/"([^"]*)",(\d+)/g)) files.push({ name, bytes: +bytes });
    if (count > 0) start += count;
    else if (start < total) {
      skipped++;
      start++;
      await link.q('SYST:ERR?'); // its -223
    }
  }
  return { files, skipped };
}

const unpacked = (blob: Blob) => new Response(blob.stream().pipeThrough(new DecompressionStream('gzip'))).blob();

export const readFile = (folder: Folder, file: DeviceFile) => tracked(read(folder, file));

// The timeout allows half the measured ~0.5 MB/s link on top of the usual 3 s.
async function read(folder: Folder, file: DeviceFile): Promise<{ name: string; blob: Blob }> {
  const [r] = await link.run([`MMEM:DATA? "${folder}/${file.name}"`], 3000 + file.bytes / 250);
  if (!r.bin) throw new Error(await refusal(r.text ?? ''));
  const blob = new Blob([r.bin as BlobPart]);
  if (!/\.gz$/i.test(file.name)) return { name: file.name, blob };
  return { name: file.name.slice(0, -3), blob: await unpacked(blob) };
}

export async function downloadFile(folder: Folder, file: DeviceFile) {
  const { name, blob } = await readFile(folder, file);
  download(name, blob);
}
