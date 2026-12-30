# Deploy — run it anywhere

Aussie Rules 3D is a **static web app**: `npm run build` produces a `dist/`
folder (HTML + JS + CSS + GLB models) that runs on any static host, any OS,
any device. There is no backend to manage.

## 1. Build

```bash
./install.sh     # once
npx vite build   # → dist/
```

## 2. Any static host

Copy `dist/` to any of:

| Host | How |
|---|---|
| **GitHub Pages** | push `dist/` to a `gh-pages` branch, or use an Actions workflow with `peaceiris/actions-gh-pages`; `vite.config.ts` already sets `base: './'` so relative paths work in a subdirectory |
| **Netlify** | drag-and-drop `dist/`, or `netlify deploy --prod --dir=dist` |
| **Vercel** | `vercel deploy --prod` (build command `npx vite build`, output `dist`) |
| **Cloudflare Pages / Firebase Hosting / S3+CloudFront** | upload `dist/` |
| **Any web server (nginx, Apache, Caddy)** | serve `dist/` as the document root |

The service worker (`sw.js`) caches the models for **offline play** and the
web app manifest makes the game **installable on phones, tablets and desktops**
from the browser.

## 3. Your own machine / LAN

```bash
./start.sh            # http://localhost:8080
./start.sh --port 80  # needs elevated permissions for port 80
```

The server binds `0.0.0.0`, so phones, tablets and consoles on the same
network can play at `http://<host-ip>:8080`.

## 4. Docker (optional)

```dockerfile
FROM node:22-alpine AS build
WORKDIR /app
COPY . .
RUN npm install && npx vite build

FROM nginx:alpine
COPY --from=build /app/dist /usr/share/nginx/html
```

```bash
docker build -t aussie-rules-3d .
docker run -p 8080:80 aussie-rules-3d
```

## 5. Desktop app (Electron)

The desktop app packages the same Vite build inside the existing Electron
shell. Its secure `app://` protocol serves packaged files directly from the
application bundle; no Vite server, local web server, network assets, or
absolute development path is needed at runtime.

```bash
npm ci
npm run desktop:build          # unpacked x64 app for this host OS
npm run desktop:smoke          # launch it and fetch-check the packaged assets
npm run desktop:package:win    # Windows x64 per-user NSIS installer
npm run desktop:package:linux  # Linux x64 AppImage (build on Linux)
npm run desktop:manifest       # SHA-256, download and unpacked byte sizes
```

The Windows installer offers a normal per-user install/uninstall flow and
Start Menu/desktop shortcuts. Linux is distributed as a portable AppImage;
users can remove it by deleting the file (there is no system installer).
Only Windows x64 and Linux x64 are configured. Build the AppImage on Linux;
Linux packaging may need host tools/libraries, and a Windows build host does
not establish Linux support.

The app starts windowed at 1280×720, is resizable, and toggles fullscreen with
F11 or Alt+Enter. Keyboard, mouse and gamepad input continue to use the
existing browser input layer. Chromium stores local settings and season data
in the per-user Electron profile; uninstalling the Windows app does not
intentionally erase that profile. Remove the profile separately if you want
to delete saved data.

The shell keeps `contextIsolation` and `sandbox` enabled, disables
`nodeIntegration`, hides the menu bar, and opens external web links in the
system browser. `npm run desktop:smoke` launches the packaged executable and
checks the app origin, game UI and model/motion/manifest assets. The generated
`release/manifest.json` records package hashes and byte sizes, plus unpacked
directory sizes where available.

The project is MIT licensed; the packaged runtime includes Electron and
three.js, and electron-builder retains their runtime package contents/notices.
The game models and motion data are shipped from `public/assets`; review their
provenance records before redistributing a release. This packaging setup does
not itself validate third-party asset licenses, code signing, or clean-machine
install/update/uninstall behavior. No such validation should be inferred from
a successful local build or smoke run.

## 6. CI verification

`npm run verify` is CI-friendly (exit code 0/1): it runs TypeScript, the full
test suite, the production build and the glTF asset checks. A GitHub Actions
job is as simple as:

```yaml
- run: npm install
- run: npm run verify
```

## Performance notes

The whole game is ~3.5 MB uncompressed (593 KB three.js + 110 KB game code +
3.3 MB GLB models, well under 1 MB gzipped JS). It runs at 60 fps on modern
phones; the renderer caps pixel ratio at 1.75 and the crowd is a single
instanced draw call.
