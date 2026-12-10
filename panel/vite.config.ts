import { defineConfig, loadEnv, type Plugin } from 'vite';
import react from '@vitejs/plugin-react';
import tailwindcss from '@tailwindcss/vite';
import { viteSingleFile } from 'vite-plugin-singlefile';

// Relative asset URLs: the same build works at / (dev, preview) and at /openosc-panel/ on GitHub Pages.
// `--mode single`: dist/single/openosc-panel.html with JS, CSS and fonts inlined, runs from file:// (no PWA files).
// `--mode bundle`: the same page without web fonts in dist/bundle, for the Wireless Module (scripts/bundle.mjs).
const single = viteSingleFile({ outputFileName: 'openosc-panel.html' });

// The woff2 files don't fit the module's flash: the font imports become empty CSS and --font-sans /
// --font-mono fall back to the system fonts (index.css).
const NO_FONTS = '\0no-fonts.css';
const noFonts: Plugin = {
  name: 'no-fonts',
  enforce: 'pre',
  resolveId: (id) => (id.startsWith('@fontsource-variable/') ? NO_FONTS : null),
  load: (id) => (id === NO_FONTS ? '' : null),
};

// Debugging only (`npm run dev`, no build has it): the module refuses a WebSocket from http://localhost (403), so
// /scpi is proxied to it with the Origin it accepts. `OPENOSC_HOST=192.168.4.1 npm run dev` for another address.
// Node's lookup of openosc.local waits ~5 s for an IPv6 answer the module never sends (measured), longer than
// the panel's 4 s open timeout: its IPv4 is resolved once, at start (restart the dev server if the module was off).
type Dns = { promises: { lookup(host: string, options: { family: 4 }): Promise<{ address: string }> } };
const node = globalThis as unknown as { process: { getBuiltinModule(id: 'node:dns'): Dns } }; // no @types/node here

async function moduleProxy(mode: string) {
  const host = loadEnv(mode, '.', 'OPENOSC_').OPENOSC_HOST || 'openosc.local';
  const ip = await node.process.getBuiltinModule('node:dns').promises.lookup(host, { family: 4 }).then((r) => r.address, () => host);
  return { '/scpi': { target: `http://${ip}:5026`, ws: true, headers: { origin: `http://${host}` } } };
}

// The build's name on the connect screen: the last commit that changed panel/ and its date, so a cached copy
// can be told from the hosted one (package.json's version stays upstream's: porting.md)
type ChildProcess = { execSync(cmd: string, options: { encoding: 'utf8'; stdio: 'pipe' }): string };
function panelBuild() {
  try {
    const cp = (globalThis as unknown as { process: { getBuiltinModule(id: 'node:child_process'): ChildProcess } }).process
      .getBuiltinModule('node:child_process');
    const out = cp.execSync('git log -1 --format="%h %cs" -- .', { encoding: 'utf8', stdio: 'pipe' }).trim();
    return out ? out.replace(' ', ' · ') : 'no git';
  } catch {
    return 'no git';
  }
}

export default defineConfig(async ({ mode, command }) => {
  const oneFile = mode === 'single' || mode === 'bundle';
  return {
    base: './',
    define: { __PANEL_BUILD__: JSON.stringify(command === 'serve' ? 'dev' : panelBuild()) },
    server: command === 'serve' ? { proxy: await moduleProxy(mode) } : {},
    plugins: [react(), tailwindcss(), oneFile && single, mode === 'bundle' && noFonts],
    // Libraries in their own chunk, loaded with the page (so the offline cache keeps it): one chunk passed 500 kB
    build: oneFile ? { outDir: `dist/${mode}`, copyPublicDir: false }
      : { rolldownOptions: { output: { codeSplitting: { groups: [{ name: 'vendor', test: /node_modules/ }] } } } },
  };
});
