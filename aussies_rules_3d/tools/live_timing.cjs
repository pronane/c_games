// Drives the production app's live RAF loop; never captures pixels.
const { app, BrowserWindow } = require('electron');
const { writeFileSync } = require('node:fs');
const { setTimeout: delay } = require('node:timers/promises');
const { createCaptureServer } = require('./capture_server.cjs');

app.commandLine.appendSwitch('enable-unsafe-swiftshader');
app.commandLine.appendSwitch('use-angle', 'swiftshader');
app.commandLine.appendSwitch('disable-gpu-sandbox');
app.disableHardwareAcceleration();

const recent = [];
let progress = null;
const annotate = (level, title, text) => {
  const escaped = String(text).replace(/%/g, '%25').replace(/\r/g, '%0D').replace(/\n/g, '%0A');
  console.log(`::${level} title=${title}::${escaped}`);
};
function fail(error) {
  annotate('error', 'Aussie live timing failed', `${error}; progress=${JSON.stringify(progress)}; browser=${JSON.stringify(recent)}`);
  app.exit(1);
}

app.whenReady().then(async () => {
  const server = createCaptureServer('dist');
  await new Promise((resolve, reject) => {
    server.once('error', reject);
    server.listen(0, '127.0.0.1', resolve);
  });
  const win = new BrowserWindow({ width: 1440, height: 810, useContentSize: true,
    webPreferences: { sandbox: true, backgroundThrottling: false } });
  win.webContents.on('console-message', (_event, _level, message) => {
    recent.push(String(message).slice(0, 350));
    if (recent.length > 8) recent.shift();
  });
  win.webContents.on('render-process-gone', (_event, details) => {
    fail(`Renderer exited: ${details.reason}`);
  });
  await win.loadURL(`http://127.0.0.1:${server.address().port}/index.html?liveTiming=1`);
  const deadline = Date.now() + 720_000;
  let lastProgress = Date.now();
  while (Date.now() < deadline) {
    const status = await win.webContents.executeJavaScript(`({
      report: window.__liveTiming ?? null,
      progress: window.__liveTimingProgress ?? null,
      error: window.__liveTimingError ?? null,
    })`);
    if (status.error) throw new Error(`Game boot failed: ${status.error}`);
    if (status.progress && status.progress.frames !== progress?.frames) {
      progress = status.progress;
      lastProgress = Date.now();
      console.log('LIVE_TIMING_PROGRESS', JSON.stringify(progress));
    }
    if (Date.now() - lastProgress > 120_000) throw new Error('No live timing progress for 120 seconds');
    const report = status.report;
    if (report) {
      const { samples, ...summary } = report;
      if (samples?.length !== 180 || summary.players !== 36) throw new Error('Incomplete live timing evidence');
      writeFileSync(process.argv[2], JSON.stringify(report, null, 2) + '\n');
      console.log(`::notice title=Aussie live timing::${JSON.stringify(summary)}`);
      app.exit(0);
      return;
    }
    await delay(10_000);
  }
  throw new Error('Timed out waiting for live timing report');
}).catch(fail);
