// The device's data folders, read-only (owner rule: no delete, no upload). While it is open the live
// loop is stopped (io.openFiles, before it opens); Close restarts it once every file read has finished (io.closeFiles).
import { Download, Loader2, RefreshCw, X } from 'lucide-react';
import { useEffect, useState } from 'react';
import * as io from '../io';
import { useDev } from '../store';
import { Btn, Seg } from '../ui';

type Listing = { files: io.DeviceFile[]; skipped: number } | { error: string } | null; // null: loading

const message = (e: unknown) => (e instanceof Error ? e.message : String(e));

function size(bytes: number) {
  if (bytes < 1024) return `${bytes} B`;
  if (bytes < 1024 * 1024) return `${(bytes / 1024).toFixed(1)} KB`;
  return `${(bytes / 1024 / 1024).toFixed(2)} MB`;
}

export function FilesDialog() {
  const [ready, setReady] = useState(false); // the live loop has stopped
  const hds = useDev((st) => st.model === 'HDS25S'); // FreeHDS keeps only the Save key's screenshots
  const [folder, setFolder] = useState<io.Folder>('SCREENSHOTS');
  const [list, setList] = useState<Listing>(null);
  const [busy, setBusy] = useState<string | null>(null); // the file being downloaded
  const [note, setNote] = useState<string | null>(null);

  const load = async (f: io.Folder) => {
    setList(null);
    setNote(null);
    try {
      setList(await io.listFolder(f));
    } catch (e) {
      setList({ error: message(e) });
    }
  };
  useEffect(() => { void io.filesReady().then(() => setReady(true)); }, []);
  useEffect(() => { if (ready) void load(folder); }, [ready, folder]);

  const fetchFile = async (f: io.DeviceFile) => {
    setBusy(f.name);
    setNote(null);
    try {
      await io.downloadFile(folder, f);
    } catch (e) {
      setNote(`${f.name}: ${message(e)}`);
    } finally {
      setBusy(null);
    }
  };
  const close = () => void io.closeFiles();

  return (
    <div className="fixed inset-0 z-30 flex items-center justify-center bg-black/60 p-4" onClick={close}>
      <div className="flex max-h-full w-xl max-w-full flex-col rounded-lg border border-border bg-panel p-4" onClick={(e) => e.stopPropagation()}>
        <div className="mb-3 flex items-center justify-between">
          <h2 className="text-sm font-semibold">Device files <span className="font-normal text-muted">· read-only · live view paused</span></h2>
          <button aria-label="Close" onClick={close} className="text-muted hover:text-fg"><X size={16} /></button>
        </div>
        <div className="mb-3 flex items-center gap-2">
          <Seg size="xs" className="min-w-0 flex-1 overflow-x-auto" value={folder} onChange={setFolder} options={io.FOLDERS.filter((id) => !hds || id === 'SCREENSHOTS').map((id) => ({ id, label: id }))} />
          <Btn onClick={() => void load(folder)} disabled={!ready || busy !== null} title="Read the folder again"><RefreshCw size={13} /></Btn>
        </div>
        <div className="min-h-32 overflow-y-auto rounded border border-border">
          <FileRows list={list} busy={busy} onDownload={(f) => void fetchFile(f)} />
        </div>
        {list && 'files' in list && list.skipped > 0 && (
          <p className="mt-2 text-xs text-amber">{list.skipped} file{list.skipped > 1 ? 's' : ''} with a name too long to list skipped.</p>
        )}
        {note && <p className="mt-2 text-xs text-danger">{note}</p>}
      </div>
    </div>
  );
}

function FileRows({ list, busy, onDownload }: { list: Listing; busy: string | null; onDownload: (f: io.DeviceFile) => void }) {
  if (!list) return <div className="flex h-32 items-center justify-center"><Loader2 className="animate-spin text-muted" /></div>;
  if ('error' in list) return <p className="p-3 text-xs text-danger">Listing failed: {list.error}</p>;
  if (!list.files.length) return <p className="p-3 text-xs text-muted">This folder is empty.</p>;
  return (
    <table className="w-full text-xs">
      <tbody>
        {list.files.map((f) => (
          <tr key={f.name} className="border-b border-border last:border-0">
            <td className="px-3 py-1.5 font-mono break-all">{f.name}</td>
            <td className="px-2 py-1.5 text-right whitespace-nowrap text-muted tabular-nums">{size(f.bytes)}</td>
            <td className="w-0 px-2 py-1">
              <Btn onClick={() => onDownload(f)} disabled={busy !== null} title={/\.gz$/i.test(f.name) ? 'Download, unpacked' : 'Download'}>
                {busy === f.name ? <Loader2 size={13} className="animate-spin" /> : <Download size={13} />}
              </Btn>
            </td>
          </tr>
        ))}
      </tbody>
    </table>
  );
}
