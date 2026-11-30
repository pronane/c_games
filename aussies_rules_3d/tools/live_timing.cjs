// Drives the production app's live RAF loop; never captures pixels.
const { app, BrowserWindow } = require('electron');
const { writeFileSync } = require('node:fs');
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
    app.exit(1);
  });
  await win.loadURL(`http://127.0.0.1:${server.address().port}/?liveTiming=1`);
  const deadline = Date.now() + 300_000;
  while (Date.now() < deadline) {
    const report = await win.webContents.executeJavaScript('window.__liveTiming ?? null');
    if (report) {
      const { samples, ...summary } = report;
      if (samples?.length !== 180 || summary.players !== 36) throw new Error('Incomplete live timing evidence');
      writeFileSync(process.argv[2], JSON.stringify(report, null, 2) + '\n');
      console.log(`::notice title=Aussie live timing::${JSON.stringify(summary)}`);
      app.exit(0);
      return;
    }
    await delay(2000);
  }
  throw new Error('Timed out waiting for live timing report');
}).catch(error => { console.error(error); app.exit(1); });
