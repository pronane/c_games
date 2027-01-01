/**
 * Aussie Rules 3D — desktop shell (Electron).
 *
 * Loads the production build (dist/) over file:// — no server required.
 * Build first (`npm run build`), then `npm run desktop`.
 *
 * Intentionally minimal:
 *   - contextIsolation + sandbox on, nodeIntegration off (the game is a
 *     plain web app with no Node dependencies),
 *   - window.open / target=_blank links are pushed to the system browser,
 *   - friendly error page when dist/ is missing instead of a blank window.
 */
const { app, BrowserWindow, shell, dialog, protocol } = require('electron');
const path = require('node:path');
const fs = require('node:fs');

const CONTENT_TYPES = {
  '.css': 'text/css; charset=utf-8',
  '.glb': 'model/gltf-binary',
  '.html': 'text/html; charset=utf-8',
  '.js': 'text/javascript; charset=utf-8',
  '.json': 'application/json; charset=utf-8',
  '.png': 'image/png',
  '.svg': 'image/svg+xml',
  '.webmanifest': 'application/manifest+json',
  '.wasm': 'application/wasm',
};

protocol.registerSchemesAsPrivileged([
  {
    scheme: 'app',
    privileges: {
      standard: true,
      secure: true,
      supportFetchAPI: true,
      corsEnabled: true,
    },
  },
]);

const APP_ROOT = app.getAppPath();
const DIST_DIR = path.join(APP_ROOT, 'dist');
const DIST_INDEX = path.join(DIST_DIR, 'index.html');
const SMOKE_REPORT_ARG = '--desktop-smoke-report=';

function installAppProtocol() {
  protocol.handle('app', (request) => {
    const url = new URL(request.url);
    if (url.hostname !== 'bundle' || !['GET', 'HEAD'].includes(request.method)) {
      return new Response('Not found', { status: 404 });
    }

    let relativePath;
    try {
      relativePath = decodeURIComponent(url.pathname.slice(1));
    } catch {
      return new Response('Not found', { status: 404 });
    }
    if (!relativePath) relativePath = 'index.html';

    const filePath = path.resolve(DIST_DIR, relativePath);
    const relativeToDist = path.relative(DIST_DIR, filePath);
    if (
      relativeToDist.startsWith('..') ||
      path.isAbsolute(relativeToDist) ||
      !fs.existsSync(filePath) ||
      !fs.statSync(filePath).isFile()
    ) {
      return new Response('Not found', { status: 404 });
    }

    const body = request.method === 'HEAD' ? null : fs.readFileSync(filePath);
    return new Response(body, {
      headers: {
        'content-type': CONTENT_TYPES[path.extname(filePath).toLowerCase()] ?? 'application/octet-stream',
      },
    });
  });
}

function runPackagedSmokeCheck(win) {
  const reportArgument = process.argv.find((argument) => argument.startsWith(SMOKE_REPORT_ARG));
  if (!reportArgument) return;

  const reportPath = path.resolve(reportArgument.slice(SMOKE_REPORT_ARG.length));
  const requiredAssets = [
    './assets/afl_player.glb',
    './assets/gaelic_player.glb',
    './assets/ball.glb',
    './assets/stadium.glb',
    './assets/afl_motion.json',
    './assets/afl_motion_features.json',
    './assets/afl_moves.json',
    './assets/afl_moves.glb',
    './assets/gait_v1.amlm',
    './manifest.webmanifest',
    './icon.svg',
  ];

  win.webContents.once('did-finish-load', async () => {
    try {
      const result = await win.webContents.executeJavaScript(`(async () => {
        const assets = await Promise.all(${JSON.stringify(requiredAssets)}.map(async (url) => {
          try {
            const response = await fetch(url);
            const bytes = await response.arrayBuffer();
            return { url, ok: response.ok, bytes: bytes.byteLength, status: response.status };
          } catch (error) {
            return { url, ok: false, bytes: 0, error: String(error) };
          }
        }));
        return {
          title: document.title,
          protocol: location.protocol,
          gameCanvas: Boolean(document.querySelector('#game')),
          playButton: Boolean(document.querySelector('#btn-play')),
          assets
        };
      })()`);
      const report = {
        ...result,
        ok:
          result.protocol === 'app:' &&
          result.gameCanvas &&
          result.playButton &&
          result.assets.every((asset) => asset.ok && asset.bytes > 0),
        checkedAt: new Date().toISOString(),
      };
      fs.mkdirSync(path.dirname(reportPath), { recursive: true });
      fs.writeFileSync(reportPath, `${JSON.stringify(report, null, 2)}\n`);
      if (!report.ok) process.exitCode = 1;
    } catch (error) {
      fs.mkdirSync(path.dirname(reportPath), { recursive: true });
      fs.writeFileSync(
        reportPath,
        `${JSON.stringify({ ok: false, error: error.stack ?? String(error) }, null, 2)}\n`,
      );
      process.exitCode = 1;
    }
    app.quit();
  });
}

function createWindow() {
  const win = new BrowserWindow({
    width: 1280,
    height: 720,
    minWidth: 960,
    minHeight: 540,
    backgroundColor: '#0b1420',
    title: 'Aussie Rules 3D',
    icon: path.join(__dirname, '..', 'public', 'icon-512.png'),
    autoHideMenuBar: true,
    webPreferences: {
      contextIsolation: true,
      nodeIntegration: false,
      sandbox: true,
    },
  });

  // External links leave the app; in-app navigation stays internal.
  win.webContents.setWindowOpenHandler(({ url }) => {
    if (/^https?:\/\//i.test(url)) shell.openExternal(url);
    return { action: 'deny' };
  });
  win.webContents.on('before-input-event', (event, input) => {
    if (input.type === 'keyDown' && (input.key === 'F11' || (input.alt && input.key === 'Enter'))) {
      event.preventDefault();
      win.setFullScreen(!win.isFullScreen());
    }
  });

  if (!fs.existsSync(DIST_INDEX)) {
    dialog.showErrorBox(
      'Aussie Rules 3D — build missing',
      'The production build was not found at dist/index.html.\n\n' +
        'Run `npm install && npm run build` first, then `npm run desktop`.',
    );
    win.loadURL(
      'data:text/html,<body style="background:#0b1420;color:#e8eef7;font-family:system-ui;display:grid;place-items:center;height:100vh;margin:0"><div><h1>Build missing</h1><p>Run <code>npm install &amp;&amp; npm run build</code>, then <code>npm run desktop</code>.</p></div></body>',
    );
    return;
  }
  runPackagedSmokeCheck(win);
  win.loadURL('app://bundle/index.html');
}

app.whenReady().then(() => {
  installAppProtocol();
  createWindow();
  app.on('activate', () => {
    if (BrowserWindow.getAllWindows().length === 0) createWindow();
  });
});

app.on('window-all-closed', () => {
  if (process.platform !== 'darwin') app.quit();
});
