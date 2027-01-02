const { app, BrowserWindow, session, dialog } = require("electron");
const { spawn } = require("child_process");
const fs = require("fs");
const http = require("http");
const https = require("https");
const path = require("path");

let serverProcess = null;
let mainWindow = null;
let studioUrl = null;

// Packaged LAN mode uses a local self-signed certificate so the phone microphone can open.
app.commandLine.appendSwitch("ignore-certificate-errors");

function resourcesRoot() {
  return app.isPackaged ? process.resourcesPath : path.join(__dirname, "stage");
}

function pythonExe() {
  const root = path.join(resourcesRoot(), "python");
  return process.platform === "win32"
    ? path.join(root, "python.exe")
    : path.join(root, "bin", "python");
}

function appRoot() {
  return path.join(resourcesRoot(), "app");
}

function dataDir() {
  return path.join(app.getPath("userData"));
}

function fetchHealth(url) {
  return new Promise((resolve, reject) => {
    const client = url.startsWith("https:") ? https : http;
    const req = client.get(url + "/api/health", { rejectUnauthorized: false }, (res) => {
      let body = "";
      res.on("data", (chunk) => {
        body += chunk;
      });
      res.on("end", () => {
        try {
          resolve(JSON.parse(body));
        } catch (err) {
          reject(err);
        }
      });
    });
    req.on("error", reject);
    req.setTimeout(1500, () => {
      req.destroy(new Error("health timeout"));
    });
  });
}

async function waitForHealth(url, timeoutMs) {
  const start = Date.now();
  let last = null;
  while (Date.now() - start < timeoutMs) {
    try {
      const health = await fetchHealth(url);
      if (health && health.service === "Fretwork Python engine") return health;
    } catch (err) {
      last = err;
    }
    await new Promise((r) => setTimeout(r, 300));
  }
  throw last || new Error("Guitar Lab server did not become ready.");
}

function ensureEmbeddedPythonPath() {
  // Embeddable CPython ignores PYTHONPATH when a ._pth file is present.
  const pythonDir = path.join(resourcesRoot(), "python");
  if (!fs.existsSync(pythonDir)) return;
  const pthName = fs.readdirSync(pythonDir).find((name) => name.endsWith("._pth"));
  if (!pthName) return;
  const pthFile = path.join(pythonDir, pthName);
  const text = fs.readFileSync(pthFile, "utf8");
  if (!text.split(/\r?\n/).includes("..\\app") && !text.split(/\r?\n/).includes("../app")) {
    fs.appendFileSync(pthFile, "\r\n..\\app\r\n");
  }
}

function startServer() {
  const python = pythonExe();
  const root = appRoot();
  const ui = path.join(root, "dist");
  const readyFile = path.join(dataDir(), "ready.url");
  fs.mkdirSync(dataDir(), { recursive: true });
  try {
    fs.unlinkSync(readyFile);
  } catch {}
  if (!fs.existsSync(python)) {
    throw new Error("The bundled Python runtime is missing: " + python);
  }
  ensureEmbeddedPythonPath();
  const env = {
    ...process.env,
    FRETWORK_PACKAGED: "1",
    FRETWORK_LAN: "1",
    FRETWORK_LOCAL_APP: "1",
    FRETWORK_ALLOW_MODEL_DOWNLOAD: "1",
    FRETWORK_ALLOW_MODEL_INSTALL: "1",
    FRETWORK_DATA_DIR: dataDir(),
    FRETWORK_UI_DIR: ui,
    PYTHONUNBUFFERED: "1",
    PYTHONPATH: root,
  };
  serverProcess = spawn(
    python,
    ["-m", "server.desktop", "--lan", "--ui", ui, "--data", dataDir(), "--ready-file", readyFile],
    { cwd: root, env, windowsHide: true },
  );
  serverProcess.stdout.on("data", (buf) => {
    const text = buf.toString();
    const match = text.match(/GUITAR_LAB_READY\s+(\S+)/);
    if (match) studioUrl = match[1];
  });
  serverProcess.stderr.on("data", (buf) => {
    process.stderr.write(buf);
  });
  serverProcess.on("exit", (code) => {
    if (mainWindow && !mainWindow.isDestroyed() && code) {
      dialog.showErrorBox("Guitar Lab", "The analysis engine stopped unexpectedly.");
    }
  });
  return readyFile;
}

function stopServer() {
  if (!serverProcess || serverProcess.killed) return;
  const pid = serverProcess.pid;
  if (process.platform === "win32" && pid) {
    spawn("taskkill", ["/pid", String(pid), "/T", "/F"], { windowsHide: true });
  } else {
    serverProcess.kill("SIGTERM");
  }
  serverProcess = null;
}

async function createWindow() {
  mainWindow = new BrowserWindow({
    width: 1280,
    height: 840,
    minWidth: 960,
    minHeight: 640,
    backgroundColor: "#101814",
    autoHideMenuBar: true,
    show: false,
    webPreferences: {
      preload: path.join(__dirname, "preload.cjs"),
      contextIsolation: true,
      nodeIntegration: false,
      sandbox: true,
    },
  });
  mainWindow.once("ready-to-show", () => {
    mainWindow.maximize();
    mainWindow.show();
  });
  await mainWindow.loadFile(path.join(__dirname, "splash.html"));

  session.defaultSession.setPermissionRequestHandler((_wc, permission, callback) => {
    callback(["media", "midi", "midiSysex", "fullscreen", "pointerLock", "display-capture"].includes(permission));
  });
  session.defaultSession.setPermissionCheckHandler((_wc, permission) => {
    return ["media", "midi", "midiSysex", "fullscreen", "pointerLock"].includes(permission);
  });

  const readyFile = startServer();
  const deadline = Date.now() + 120000;
  while (!studioUrl && Date.now() < deadline) {
    if (fs.existsSync(readyFile)) {
      studioUrl = fs.readFileSync(readyFile, "utf8").trim();
      break;
    }
    await new Promise((r) => setTimeout(r, 150));
  }
  if (!studioUrl) throw new Error("The analysis engine did not report a local address.");
  session.defaultSession.setCertificateVerifyProc((_req, callback) => callback(0));
  await waitForHealth(studioUrl, 120000);
  await mainWindow.loadURL(studioUrl);
}

app.whenReady().then(createWindow).catch((err) => {
  dialog.showErrorBox("Guitar Lab failed to start", String(err && err.message ? err.message : err));
  stopServer();
  app.quit();
});

app.on("window-all-closed", () => {
  stopServer();
  app.quit();
});

app.on("before-quit", () => {
  stopServer();
});
