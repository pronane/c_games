// Drives the production app's live RAF loop; never captures pixels.
const { app, BrowserWindow } = require('electron');
const { writeFileSync, mkdirSync } = require('node:fs');
const path = require('node:path');
const { setTimeout: delay } = require('node:timers/promises');
const { createCaptureServer } = require('./capture_server.cjs');
const { captureBudget, deadlineReason } = require('./capture_budget.cjs');
const { validateTimingReport } = require('./live_timing_validation.cjs');
const output = path.resolve(process.env.LIVE_TIMING_OUTPUT || process.argv[2]);
const statusFile = path.resolve(process.env.LIVE_TIMING_STATUS || path.join(path.dirname(output), 'status.json'));
const budget = captureBudget(840000, 120000);
const started = Date.now();
let lastProgress = started, lastFrames = -1;
let progress = null;
const recent = [];
mkdirSync(path.dirname(output), { recursive: true });
mkdirSync(path.dirname(statusFile), { recursive: true });
const persist = (outcome, error = null) => {
  const state = { outcome, error, budget, wallSeconds: (Date.now() - started) / 1000, progress, browser: recent };
  writeFileSync(statusFile, JSON.stringify(state, null, 2));
  return state;
};
const annotate = (level, title, text) => {
  const escaped = String(text).replace(/%/g, '%25').replace(/\r/g, '%0D').replace(/\n/g, '%0A');
  console.log(`::${level} title=${title}::${escaped}`);
};
function fail(error) {
  annotate('error', 'Aussie live timing failed', JSON.stringify(persist('failed', String(error))));
  app.exit(1);
}
persist('starting');
app.commandLine.appendSwitch('enable-unsafe-swiftshader');
app.commandLine.appendSwitch('use-angle', 'swiftshader');
app.commandLine.appendSwitch('disable-gpu-sandbox');
app.disableHardwareAcceleration();

app.whenReady().then(async () => {
  const server = createCaptureServer('dist');
  await new Promise((resolve, reject) => {
    server.once('error', reject);
    server.listen(0, '127.0.0.1', resolve);
  });
  const win = new BrowserWindow({ width: 1440, height: 810, useContentSize: true,
    webPreferences: { sandbox: true, backgroundThrottling: false } });
  win.webContents.on('console-message', (event, _level, message) => {
    recent.push(String(event?.message ?? message ?? '').slice(0, 350));
    if (recent.length > 8) recent.shift();
  });
  win.webContents.on('render-process-gone', (_event, details) => fail(`Renderer exited: ${details.reason}`));
  await win.loadURL(`http://127.0.0.1:${server.address().port}/index.html?liveTiming=1`);
  while (true) {
    const status = await win.webContents.executeJavaScript(`({
      report: window.__liveTiming ?? null,
      progress: window.__liveTimingProgress ?? null,
      error: window.__liveTimingError ?? null,
    })`);
    progress = status.progress;
    if (status.error) throw new Error(`Game boot failed: ${status.error}`);
    if (Number.isInteger(progress?.frames) && progress.frames > lastFrames) {
      lastFrames = progress.frames;
      lastProgress = Date.now();
      console.log(`LIVE_TIMING_PROGRESS ${JSON.stringify(persist('sampling'))}`);
    }
    const reason = deadlineReason(Date.now(), started, lastProgress, budget);
    if (reason) throw new Error(reason);
    const report = status.report;
    if (report) {
      validateTimingReport(report);
      const { samples, ...summary } = report;
      writeFileSync(output, JSON.stringify(report, null, 2) + '\n');
      persist('complete');
      annotate('notice', 'Aussie live timing', JSON.stringify(summary));
      app.exit(0);
      return;
    }
    await delay(10_000);
  }
}).catch(fail);
