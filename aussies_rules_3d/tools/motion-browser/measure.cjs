const { app, BrowserWindow, session } = require('electron');
const { readdirSync, readFileSync, writeFileSync } = require('node:fs');
const { join } = require('node:path');
const { gzipSync } = require('node:zlib');
const { setTimeout: wait } = require('node:timers/promises');
const { createCaptureServer } = require('../capture_server.cjs');
const root = 'build/motion-browser';

// Last-window closure is expected between isolated trials; only exit after reporting.
app.on('window-all-closed', () => {});

function payload(dir) {
  const code = readdirSync(dir, { recursive: true }).filter(name => /\.(js|mjs|wasm)$/.test(name));
  return code.reduce((size, name) => {
    const bytes = readFileSync(join(dir, name));
    return { raw: size.raw + bytes.length, gzip: size.gzip + gzipSync(bytes).length };
  }, { raw: 0, gzip: 0 });
}

app.whenReady().then(async () => {
  const server = createCaptureServer(root);
  await new Promise((resolve, reject) => {
    server.once('error', reject);
    server.listen(0, '127.0.0.1', resolve);
  });
  const report = { browser: process.versions.chrome, runs: [] };
  for (let trial = 0; trial < 5; trial++) {
    const pair = {};
    for (const variant of (trial % 2 ? ['wasm', 'ts'] : ['ts', 'wasm'])) {
      const isolated = session.fromPartition(`motion-${trial}-${variant}`, { cache: false });
      const win = new BrowserWindow({ show: false, webPreferences: { session: isolated, sandbox: true } });
      console.log(`Motion benchmark trial ${trial + 1}/5: ${variant}`);
      await win.loadURL(`http://127.0.0.1:${server.address().port}/${variant}/index.html`);
      for (let poll = 0; poll < 100; poll++) {
        const result = await win.webContents.executeJavaScript('window.motionBenchmark ?? window.motionBenchmarkError ?? null');
        if (typeof result === 'string') throw new Error(result);
        if (result) { pair[variant] = result; break; }
        await wait(100);
      }
      win.destroy();
      if (pair[variant]?.queries !== 236) throw new Error(`Missing ${variant} results`);
    }
    const { matches: ts, admissible, ...tsMetrics } = pair.ts;
    const { matches: wasm, admissible: wasmAdmissible, ...wasmMetrics } = pair.wasm;
    if (JSON.stringify(admissible) !== JSON.stringify(wasmAdmissible) ||
        ts.some((id, i) => id !== wasm[i] && admissible[i].length < 2)) throw new Error('Browser parity failed');
    report.runs.push({ ts: tsMetrics, wasm: wasmMetrics });
  }
  report.payload = { ts: payload(join(root, 'ts')), wasm: payload(join(root, 'wasm')) };
  report.delta = { raw: report.payload.wasm.raw - report.payload.ts.raw, gzip: report.payload.wasm.gzip - report.payload.ts.gzip };
  writeFileSync(join(root, 'report.json'), JSON.stringify(report, null, 2));
  console.log(`::notice title=Motion browser benchmark::${JSON.stringify(report)}`);
  app.exit(0);
}).catch(error => { console.log(`::error title=Motion browser benchmark::${String(error).replace(/[\r\n]/g, ' ')}`); app.exit(1); });
