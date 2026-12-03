// After `vite build --mode bundle`: gzip the page for the Wireless Module and enforce its flash budget.
// The firmware embeds dist/bundle/openosc-panel.html.gz and serves it at /panel/ with Content-Encoding: gzip
// (OpenOSC src/esp32c3/main/portal.cpp). LIMIT is the panel the 0.22.18 module app already carries
// (218,002 B in esp32c3-addon-app-v0.22.18.bin, 97 KB left in its 1.5 MB partition): never take more flash.
import { readFileSync, rmSync, writeFileSync } from 'node:fs';
import { gzipSync } from 'node:zlib';

const LIMIT = 218_000;
const page = 'dist/bundle/openosc-panel.html';

const gz = gzipSync(readFileSync(page), { level: 9 });
writeFileSync(`${page}.gz`, gz);
rmSync(page);
if (gz.length > LIMIT) {
  console.error(`openosc-panel.html.gz is ${gz.length} B, over the module's ${LIMIT} B budget`);
  process.exit(1);
}
console.log(`openosc-panel.html.gz ${gz.length} B (budget ${LIMIT} B)`);
