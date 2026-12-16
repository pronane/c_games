const { captureWindowOptions, assertCaptureViewport } = require('./capture_viewport.cjs');
const { advancePresentedState } = require('./capture_presentation.cjs');
/**
 * CI screenshot capture for the Aussies Rules Motion A/B workflow.
 *
 * Not part of the shipped app: loads the production build (dist/index.html)
 * exactly like electron/main.cjs does, waits for the attract demo to boot,
 * then saves N frames + a console-error log for A/B comparison.
 *
 *   electron tools/ci_capture.cjs --out build/motion-ab/original [--frames 30] [--interval-ms 600] [--settle-ms 15000]
 *          [--ticks-per-frame 30] [--preview-every 6]
 *
 * Software WebGL: hardware acceleration is disabled on purpose (CI runners
 * have no GPU); Chrome needs --enable-unsafe-swiftshader for software WebGL.
 */
const { app, BrowserWindow } = require('electron');
const path = require('node:path');
const fs = require('node:fs');
const crypto = require('node:crypto');
const { captureBudget, deadlineReason } = require('./capture_budget.cjs');
const { createCaptureServer } = require('./capture_server.cjs');

app.commandLine.appendSwitch('enable-unsafe-swiftshader');
app.commandLine.appendSwitch('use-angle', 'swiftshader');
app.commandLine.appendSwitch('disable-gpu-sandbox');
try { app.disableHardwareAcceleration(); } catch { /* headless */ }

const take = (flag, fallback) => {
  const i = process.argv.indexOf(flag);
  return i !== -1 && process.argv[i + 1] ? process.argv[i + 1] : fallback;
};
const OUT = path.resolve(take('--out', 'build/motion-ab'));
const QUERY_RAW = take('--query', '');
const QUERY = {};
for (const pair of QUERY_RAW.split('&').filter(Boolean)) {
  const i = pair.indexOf('=');
  if (i > 0) QUERY[pair.slice(0, i)] = decodeURIComponent(pair.slice(i + 1));
}
const TICKS_PER_FRAME = Number(take('--ticks-per-frame', '30'));
if (!Number.isInteger(TICKS_PER_FRAME) || TICKS_PER_FRAME < 1 || TICKS_PER_FRAME > 600) throw new Error('Invalid ticks-per-frame');
// Which frames also get a JPEG small enough for the annotation transport. Legs that
// need a specific moment (the peel, #694) set it to 1 and publish a window of their own
// choosing; the other legs keep the sparse default and publish by frame number.
const PREVIEW_EVERY = Number(take('--preview-every', '6'));
if (!Number.isInteger(PREVIEW_EVERY) || PREVIEW_EVERY < 1 || PREVIEW_EVERY > 600) throw new Error('Invalid preview-every');
const budget = captureBudget(Number(take('--timeout-ms', '220000')), Number(take('--stall-ms', '60000')));
const started = Date.now();
let lastProgress = started;
let exitReason = 'capture-error';
const recording = [];
const FRAMES = Number(take('--frames', '30'));
const INTERVAL_MS = Number(take('--interval-ms', '600'));
const SETTLE_MS = Number(take('--settle-ms', '15000'));

fs.mkdirSync(OUT, { recursive: true });
const consoleLog = [];
let finishing = false;

function main() {
  const win = new BrowserWindow({
    ...captureWindowOptions(),
    show: false,
    backgroundColor: '#0b1420',
    webPreferences: { contextIsolation: true, nodeIntegration: false, sandbox: true, backgroundThrottling: false },
  });
  win.webContents.on('console-message', (event, _level, message) => {
    consoleLog.push(String(event?.message ?? message ?? ''));
  });
  win.webContents.on('render-process-gone', (_e, details) => {
    consoleLog.push('RENDER PROCESS GONE: ' + JSON.stringify(details));
    finish(1);
  });

  // Exercise the browser build over HTTP, as users do. file:// fetch support
  // varies across Electron/Chromium and can strand GLB/JSON loading at startup.
  const server = createCaptureServer(path.resolve(__dirname, '..', 'dist'));
  server.on('error', err => { consoleLog.push('CAPTURE_SERVER_FAILED: ' + err); finish(1); });
  server.listen(0, '127.0.0.1', () => {
    const query = new URLSearchParams(QUERY).toString();
    win.loadURL(`http://127.0.0.1:${server.address().port}/index.html?${query}`)
      .catch(err => { consoleLog.push('LOAD_FAILED: ' + err); finish(1); });
  });

  // Never call a successfully loaded HTML page a successfully booted game.
  const deadline = Date.now() + 120000;
  const waitForGame = async () => {
    if (Date.now() > deadline) { consoleLog.push('CAPTURE_NOT_READY: game did not render within 120s'); return finish(1); }
    try {
      const ready = await win.webContents.executeJavaScript('window.__captureReady === true');
      if (ready) {
        await assertCaptureViewport(win.webContents);
        lastProgress = Date.now();
        consoleLog.push('CAPTURE_READY: first game frame rendered');
        return setTimeout(() => capture(win, 0), SETTLE_MS);
      }
    } catch (err) { consoleLog.push('readiness probe: ' + err); return finish(1); }
    setTimeout(waitForGame, 250);
  };
  win.webContents.once('did-finish-load', waitForGame);
  win.webContents.on('did-fail-load', (_event, code, description) => {
    consoleLog.push(`LOAD_FAILED ${code}: ${description}`); finish(1);
  });
  // Also covers a renderer IPC readiness probe that never resolves.
  setInterval(() => {
    const reason = deadlineReason(Date.now(), started, lastProgress, budget);
    if (reason) { exitReason = reason; consoleLog.push(`${reason} frames=${recording.length}/${FRAMES}`); finish(1); }
  }, 1000);
}

async function capture(win, i) {
  if (finishing) return;
  if (i >= FRAMES) { exitReason = 'complete'; return finish(0); }
  if (QUERY.drive === 'manual') {
    try {
      await assertCaptureViewport(win.webContents);
      const state = await advancePresentedState(win.webContents, TICKS_PER_FRAME);
      fs.writeFileSync(path.join(OUT, `state-${String(i).padStart(3, '0')}.json`), JSON.stringify(state, null, 2));
    } catch (err) { consoleLog.push('capture scenario failed: ' + err); return finish(1); }
  }
  win.webContents.capturePage().then((img) => {
    const file = path.join(OUT, `frame-${String(i).padStart(3, '0')}.png`);
    try {
      fs.writeFileSync(file, img.toPNG());
      lastProgress = Date.now();
      if (QUERY.drive === 'manual') {
        const stateFile = `state-${String(i).padStart(3, '0')}.json`;
        const digest = name => crypto.createHash('sha256').update(fs.readFileSync(path.join(OUT, name))).digest('hex');
        recording.push({ index: i, image: path.basename(file), state: stateFile,
          imageSha256: digest(path.basename(file)), stateSha256: digest(stateFile) });
      }
      // A small set of game-only JPEGs can also travel through check annotations.
      if (QUERY.drive === 'manual' && i % PREVIEW_EVERY === 0) {
        let preview = img.resize({ width: 480 }).toJPEG(35);
        if (preview.length > 10000) preview = img.resize({ width: 400 }).toJPEG(25);
        if (preview.length > 10000) preview = img.resize({ width: 320 }).toJPEG(15);
        if (preview.length > 10000) throw new Error('Preview exceeds annotation transport budget');
        fs.writeFileSync(path.join(OUT, `preview-${String(i).padStart(3, '0')}.jpg`), preview);
      }
    } catch (err) {
      consoleLog.push('capturePage failed: ' + err);
      return finish(1);
    }
    setTimeout(() => capture(win, i + 1), INTERVAL_MS);
  }).catch(err => { consoleLog.push('capturePage failed: ' + err); finish(1); });
}

function finish(code) {
  if (finishing) return;
  finishing = true;
  try {
    fs.writeFileSync(path.join(OUT, 'recording.json'), JSON.stringify({ simulationHz: 60, ticksPerFrame: TICKS_PER_FRAME,
      wallSeconds: (Date.now() - started) / 1000, exitReason, budget, expectedFrames: FRAMES, complete: code === 0 && recording.length === FRAMES, frames: recording }, null, 2));
    fs.writeFileSync(path.join(OUT, 'console.log'), consoleLog.join('\n'));
    const frames = fs.readdirSync(OUT).filter((f) => f.endsWith('.png'));
    let bytes = 0;
    for (const f of frames) bytes += fs.statSync(path.join(OUT, f)).size;
    fs.writeFileSync(
      path.join(OUT, 'summary.json'),
      JSON.stringify({ exitReason, budget, expectedFrames: FRAMES, frames: frames.length, pngBytes: bytes, consoleLines: consoleLog.length }, null, 2)
    );
    console.log(`captured ${frames.length} frame(s), ${bytes} bytes, ${consoleLog.length} console lines`);
  } catch (err) {
    console.error('finish() error', err);
    code = 1;
  }
  process.exit(code);
}

app.whenReady().then(main);
