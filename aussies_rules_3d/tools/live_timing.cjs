// Drives the production app's live RAF loop; never captures pixels.
const { app, BrowserWindow } = require('electron');
const { writeFileSync, mkdirSync } = require('node:fs');
const path = require('node:path');
const { captureBudget, deadlineReason } = require('./capture_budget.cjs');
const { validateTimingReport } = require('./live_timing_validation.cjs');
const output = process.argv[2];
const budget = captureBudget(840000, 120000);
const started = Date.now();
let lastProgress = started, lastFrames = -1;
let progress = null;
mkdirSync(path.dirname(output), { recursive: true });
const persist = (outcome, error = null) => {
  const state = { outcome, error, budget, wallSeconds: (Date.now() - started) / 1000, progress };
  writeFileSync(path.join(path.dirname(output), 'status.json'), JSON.stringify(state, null, 2));
  return state;
};
persist('starting');
const { setTimeout: delay } = require('node:timers/promises');
const { createCaptureServer } = require('./capture_server.cjs');

app.commandLine.appendSwitch('enable-unsafe-swiftshader');
app.commandLine.appendSwitch('use-angle', 'swiftshader');
app.disableHardwareAcceleration();

app.whenReady().then(async () => {
  const server = createCaptureServer('dist');
  await new Promise((resolve, reject) => {
    server.once('error', reject);
    server.listen(0, '127.0.0.1', resolve);
  });
  const win = new BrowserWindow({ width: 1440, height: 810, useContentSize: true,
    webPreferences: { sandbox: true, backgroundThrottling: false } });
  win.webContents.on('render-process-gone', (_event, details) => {
    console.error('Renderer exited:', details.reason);
    persist('renderer-exited', details.reason);
    app.exit(1);
  });
  win.webContents.on('console-message', (_event, level, message) => {
    if (level >= 2) console.error('Renderer:', message);
  });
  await win.loadURL(`http://127.0.0.1:${server.address().port}/?liveTiming=1`);
  while (true) {
    progress = await win.webContents.executeJavaScript('window.__liveTimingProgress ?? null');
    if (Number.isInteger(progress?.frames) && progress.frames > lastFrames) {
      lastFrames = progress.frames;
      lastProgress = Date.now();
      console.log(`LIVE_TIMING_PROGRESS ${JSON.stringify(persist('sampling'))}`);
    }
    const reason = deadlineReason(Date.now(), started, lastProgress, budget);
    if (reason) throw new Error(reason);
    const report = await win.webContents.executeJavaScript('window.__liveTiming ?? null');
    if (report) {
      validateTimingReport(report);
      const { samples, ...summary } = report;
      writeFileSync(process.argv[2], JSON.stringify(report, null, 2) + '\n');
      persist('complete');
      console.log(`::notice title=Aussie live timing::${JSON.stringify(summary)}`);
      app.exit(0);
      return;
    }
    await delay(2000);
  }
}).catch(error => {
  console.error(`::error title=Aussie live timing failed::${JSON.stringify(persist('failed', String(error))).replace(/%/g, '%25')}`);
  app.exit(1);
});
