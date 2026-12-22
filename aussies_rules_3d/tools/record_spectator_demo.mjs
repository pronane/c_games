#!/usr/bin/env node
/**
 * Deterministic recorder for the plain non-manual `?ab=1` spectator entry URL (#1032, #1033).
 *
 * Unlike tools/record_match.mjs (which uses the opt-in `recordMatch=1` bridge and fixed
 * `AFL_SETTINGS` 20-minute quarters), this script navigates to the EXACT plain URL `?ab=1`
 * (no `drive=manual`, no `recordMatch`, no `lod` or `post` overrides — default URL settings) and
 * pumps the game's real `requestAnimationFrame` callbacks from a manual queue with a fixed clock:
 *   frame.lastTime = 100000 before frame 0
 *   frame f timestamp tMs = 100000 + (f + 1) * (1000 / fps)
 * At 15 fps every RAF delivers dt = 1/15 s through `sportsSimFrame(this.demoAccum, dt, false)`
 * (max 4 catch-up steps at 1/60 s), advancing `demoSim` exactly 4 sim ticks per captured frame
 * (3600 sim ticks over 60 s = 900 frames). It never calls `startAttract()` itself; it records the
 * demo simulation that `?ab=1` actually runs (`sim.attract === true`, `seed = 0x5eed5eed`,
 * `quarterSeconds = 300` on stock `startAttract`), wrapping `demoSim.update` read-only so
 * per-sim-tick traces use the exact `src/recording/trace.ts` format & `Sha256` from `sha256.ts`.
 *
 * Captures DOM + WebGL via CDP `Page.captureScreenshot` piped to ffmpeg (`image2pipe` -> libx264
 * yuv420p at requested fps). Config errors exit 2 with `RECORD_MATCH_CONFIG_ERROR` and ZERO files
 * or directories created. Manifests keep `humanReview:"pending"`, `humanReviewApproved:false`,
 * `continuousUnedited:true` and pass `shared/acceptance/validate_capture_manifest.mjs`.
 */
import fs from 'node:fs';
import http from 'node:http';
import os from 'node:os';
import path from 'node:path';
import crypto from 'node:crypto';
import { spawn, spawnSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';
import { loadCaptureSchema, validateCaptureManifest } from '../../shared/acceptance/validate_capture_manifest.mjs';

const HERE = path.dirname(fileURLToPath(import.meta.url));
const AUSSIE_DIR = path.resolve(HERE, '..');
const REPO_ROOT = path.resolve(AUSSIE_DIR, '..');
const TOOL_VERSION = 'aussie-spectator-demo-recorder/1.0';
const T0_MS = 100000;
const UNIQUE_METHOD =
  'decode MP4 via ffmpeg (-v error -i mp4 -f rawvideo -pix_fmt rgb24 -) to raw rgb24; frame 0 is unique; frame i>0 is a duplicate iff its raw rgb24 bytes are byte-identical to frame i-1; uniqueFrames + duplicateFrames == decodedFrames';

const USAGE = `Usage: node tools/record_spectator_demo.mjs --record-match out.mp4 [options]
Options:
  --record-seconds N          Simulation duration in seconds (default 60 if neither duration flag given)
  --record-ticks N            Simulation duration in 60Hz ticks (XOR --record-seconds)
  --record-fps N              Capture fps; must divide 60 (default 15 -> 4 sim ticks per frame)
  --record-width W            Positive even width (default 640)
  --record-height H           Positive even height (default 360)
  --record-max-wall-seconds N Safety ceiling on recording-loop wall seconds (default 21600)
  --manifest PATH             Sidecar manifest path (default <mp4>.manifest.json)
  --trace-out PATH            Per-sim-tick trace JSONL (default <mp4>.trace.jsonl)
  --record-event-trace PATH   Per-tick event trace JSONL (default <mp4>.events.jsonl)
  --record-frame-trace PATH   Per-captured-frame trace JSONL (default <mp4>.frames.jsonl)
  --record-contact-sheet      Also write <mp4>.contact.jpg contact sheet via ffmpeg tile filter
  --record-frames DIR         Also extract 8 timestamped PNG stills into DIR from the unedited MP4
  --dist DIR                  Built Aussie dist/ folder served at exact /?ab=1 (default aussies_rules_3d/dist)
  --repo-root DIR             Git checkout used for repoSha/dirtyWorktree/assetHashes (default repo root of script)
  --trace-bundle FILE         Prebuilt IIFE bundle exporting window.__PT={formatAussieTickLine,formatAussieEventLine,Sha256} (default: esbuild build in os tmpdir)
  --ffmpeg BIN                ffmpeg binary (default $FFMPEG or ffmpeg on PATH)
  --chrome BIN                Chrome/Chromium binary (default $CHROME_PATH or auto-detected)
`;

function configError(msg) {
  process.stderr.write(`RECORD_MATCH_CONFIG_ERROR: ${msg}\n`);
  process.exit(2);
}
function strictIntArg(s) {
  if (typeof s !== 'string' || !/^-?\d+$/.test(s)) return null;
  const v = Number(s);
  return Number.isSafeInteger(v) ? v : null;
}
function strictPosNumArg(s) {
  if (typeof s !== 'string' || !/^\d+(\.\d+)?$/.test(s)) return null;
  const v = Number(s);
  return Number.isFinite(v) && v > 0 ? v : null;
}

function parseArgs(argv) {
  if (argv.includes('--help') || argv.includes('-h')) { process.stdout.write(USAGE); process.exit(0); }
  const cfg = {
    seconds: null, ticks: null, fps: 15, width: 640, height: 360,
    maxWallSeconds: 21600, contactSheet: false, stillsDir: null,
    dist: path.join(AUSSIE_DIR, 'dist'), repoRoot: REPO_ROOT, traceBundle: null,
    ffmpeg: process.env.FFMPEG || 'ffmpeg', chrome: process.env.CHROME_PATH || null,
    mp4: null, manifest: null, trace: null, eventTrace: null, frameTrace: null, argv,
  };
  const strFlags = new Map([
    ['--record-match', 'mp4'], ['--manifest', 'manifest'], ['--trace-out', 'trace'],
    ['--record-event-trace', 'eventTrace'], ['--record-frame-trace', 'frameTrace'],
    ['--record-frames', 'stillsDir'], ['--dist', 'dist'], ['--repo-root', 'repoRoot'],
    ['--trace-bundle', 'traceBundle'], ['--ffmpeg', 'ffmpeg'], ['--chrome', 'chrome'],
  ]);
  for (let i = 0; i < argv.length; i++) {
    const a = argv[i];
    if (strFlags.has(a)) {
      if (i + 1 >= argv.length || argv[i + 1].startsWith('--')) configError(`${a} requires a value`);
      cfg[strFlags.get(a)] = argv[++i];
    } else if (a === '--record-seconds') {
      if (i + 1 >= argv.length) configError('--record-seconds requires a value');
      cfg.seconds = strictPosNumArg(argv[++i]);
      if (!cfg.seconds) configError('--record-seconds must be a positive number');
    } else if (a === '--record-ticks') {
      if (i + 1 >= argv.length) configError('--record-ticks requires a value');
      cfg.ticks = strictIntArg(argv[++i]);
      if (!cfg.ticks || cfg.ticks <= 0) configError('--record-ticks must be a positive integer');
    } else if (a === '--record-fps') {
      if (i + 1 >= argv.length) configError('--record-fps requires a value');
      cfg.fps = strictIntArg(argv[++i]);
      if (!cfg.fps || cfg.fps <= 0 || 60 % cfg.fps !== 0) configError('--record-fps must divide 60');
    } else if (a === '--record-width' || a === '--record-height') {
      if (i + 1 >= argv.length) configError(`${a} requires a value`);
      const v = strictIntArg(argv[++i]);
      if (!v || v < 64 || v > 7680 || v % 2 !== 0) configError(`${a} must be an even integer in [64,7680]`);
      cfg[a === '--record-width' ? 'width' : 'height'] = v;
    } else if (a === '--record-max-wall-seconds') {
      if (i + 1 >= argv.length) configError('--record-max-wall-seconds requires a value');
      cfg.maxWallSeconds = strictPosNumArg(argv[++i]);
      if (!cfg.maxWallSeconds) configError('--record-max-wall-seconds must be > 0');
    } else if (a === '--record-contact-sheet') cfg.contactSheet = true;
    else configError(`unknown argument '${a}'`);
  }
  if (!cfg.mp4) configError('--record-match <out.mp4> is required');
  if (cfg.seconds !== null && cfg.ticks !== null) configError('--record-seconds and --record-ticks are mutually exclusive');
  cfg.targetTicks = cfg.ticks !== null ? cfg.ticks : Math.round((cfg.seconds !== null ? cfg.seconds : 60) * 60);
  cfg.ticksPerFrame = 60 / cfg.fps;
  cfg.expectedFrames = Math.ceil(cfg.targetTicks / cfg.ticksPerFrame);
  const abs = (p) => path.resolve(p);
  cfg.mp4Abs = abs(cfg.mp4);
  cfg.manifestAbs = cfg.manifest ? abs(cfg.manifest) : `${cfg.mp4Abs}.manifest.json`;
  cfg.traceAbs = cfg.trace ? abs(cfg.trace) : `${cfg.mp4Abs}.trace.jsonl`;
  cfg.eventAbs = cfg.eventTrace ? abs(cfg.eventTrace) : `${cfg.mp4Abs}.events.jsonl`;
  cfg.frameTraceAbs = cfg.frameTrace ? abs(cfg.frameTrace) : `${cfg.mp4Abs}.frames.jsonl`;
  cfg.stillsDirAbs = cfg.stillsDir ? abs(cfg.stillsDir) : null;
  cfg.distAbs = abs(cfg.dist);
  cfg.repoRootAbs = abs(cfg.repoRoot);
  if (cfg.traceBundle) cfg.traceBundleAbs = abs(cfg.traceBundle);
  return cfg;
}

function sha256Buffer(buf) { return crypto.createHash('sha256').update(buf).digest('hex'); }
function sha256File(p) { return sha256Buffer(fs.readFileSync(p)); }
function isHex64(s) { return typeof s === 'string' && /^[0-9a-f]{64}$/.test(s); }
function gitOut(args, cwd) {
  const r = spawnSync('git', args, { cwd, encoding: 'utf8', maxBuffer: 16 * 1024 * 1024 });
  return r && r.status === 0 ? (r.stdout || '').trim() : null;
}
function assetHashesMap(repoRootAbs) {
  const aussieDir = path.join(repoRootAbs, 'aussies_rules_3d');
  const pubDir = path.join(aussieDir, 'public', 'assets');
  const trackedOut = gitOut(['ls-files', '-z', '--', 'public/assets'], aussieDir);
  let rels = [];
  if (trackedOut !== null) {
    rels = trackedOut.split('\0').map(s => s.trim()).filter(s => s.startsWith('public/assets/') && s.length > 'public/assets/'.length);
  }
  const out = {};
  for (const rel of rels.sort()) {
    const fp = path.join(aussieDir, rel);
    if (fs.existsSync(fp) && fs.statSync(fp).isFile()) out[`aussies_rules_3d/${rel}`] = sha256File(fp);
  }
  return out;
}

function detectChrome() {
  if (process.env.CHROME_PATH) return process.env.CHROME_PATH;
  for (const c of ['chromium', 'chromium-browser', 'google-chrome', 'google-chrome-stable']) {
    const r = spawnSync('sh', ['-c', `command -v ${c}`], { encoding: 'utf8' });
    if (r.status === 0 && r.stdout.trim()) return r.stdout.trim();
  }
  return null;
}

function buildTraceBundle(cfg) {
  if (cfg.traceBundleAbs) {
    if (!fs.existsSync(cfg.traceBundleAbs)) throw new Error(`--trace-bundle not found: ${cfg.traceBundleAbs}`);
    return fs.readFileSync(cfg.traceBundleAbs, 'utf8');
  }
  const aussieSrcDir = path.join(cfg.repoRootAbs, 'aussies_rules_3d', 'src', 'recording');
  const entryPath = path.join(os.tmpdir(), `plain-trace-entry-${process.pid}.ts`);
  const outPath = path.join(os.tmpdir(), `plain-trace-bundle-${process.pid}.js`);
  fs.writeFileSync(entryPath,
    `export { formatAussieTickLine, formatAussieEventLine, TRACE_HASH_SCOPE_NOTE } from ${JSON.stringify(path.join(aussieSrcDir, 'trace.ts'))};\n` +
    `export { Sha256 } from ${JSON.stringify(path.join(aussieSrcDir, 'sha256.ts'))};\n`);
  const candidates = [
    path.join(cfg.repoRootAbs, 'aussies_rules_3d', 'node_modules', '.bin', 'esbuild'),
    path.join(AUSSIE_DIR, 'node_modules', '.bin', 'esbuild'),
  ];
  const esbuildBin = candidates.find(p => fs.existsSync(p));
  if (!esbuildBin) throw new Error('esbuild not found for trace formatter bundle; pass --trace-bundle FILE');
  try {
    const r = spawnSync(esbuildBin, [entryPath, '--bundle', '--format=iife', '--global-name=window.__PT', `--outfile=${outPath}`], { encoding: 'utf8' });
    if (r.status !== 0) throw new Error(`esbuild failed: ${r.stderr}`);
    return fs.readFileSync(outPath, 'utf8');
  } finally {
    try { fs.rmSync(entryPath, { force: true }); } catch { /* ignore */ }
    try { fs.rmSync(outPath, { force: true }); } catch { /* ignore */ }
  }
}

function startStaticServer(rootDir) {
  const mime = {
    '.html': 'text/html; charset=utf-8', '.js': 'text/javascript; charset=utf-8', '.mjs': 'text/javascript; charset=utf-8',
    '.css': 'text/css; charset=utf-8', '.json': 'application/json; charset=utf-8', '.glb': 'model/gltf-binary',
    '.amlm': 'application/octet-stream', '.png': 'image/png', '.jpg': 'image/jpeg', '.jpeg': 'image/jpeg',
    '.webp': 'image/webp', '.svg': 'image/svg+xml', '.ico': 'image/x-icon', '.woff': 'font/woff', '.woff2': 'font/woff2',
    '.wasm': 'application/wasm', '.webmanifest': 'application/manifest+json', '.mp3': 'audio/mpeg', '.ogg': 'audio/ogg', '.wav': 'audio/wav',
  };
  return new Promise((resolve, reject) => {
    const server = http.createServer((req, res) => {
      try {
        const urlObj = new URL(req.url || '/', 'http://127.0.0.1');
        let rel = decodeURIComponent(urlObj.pathname);
        if (rel === '/' || rel === '') rel = '/index.html';
        const abs = path.resolve(rootDir, '.' + rel);
        if (!abs.startsWith(rootDir + path.sep) && abs !== rootDir) { res.writeHead(403); res.end('forbidden'); return; }
        if (!fs.existsSync(abs) || !fs.statSync(abs).isFile()) { res.writeHead(404); res.end('not found'); return; }
        const ext = path.extname(abs).toLowerCase();
        res.writeHead(200, { 'Content-Type': mime[ext] || 'application/octet-stream', 'Cache-Control': 'no-store' });
        fs.createReadStream(abs).pipe(res);
      } catch {
        try { res.writeHead(500); res.end('server error'); } catch { /* ignore */ }
      }
    });
    server.once('error', reject);
    server.listen(0, '127.0.0.1', () => resolve({ server, port: server.address().port }));
  });
}

function createCdp(wsUrl) {
  const ws = new WebSocket(wsUrl);
  let nextId = 0;
  const pending = new Map();
  ws.addEventListener('message', (ev) => {
    let msg;
    try { msg = JSON.parse(typeof ev.data === 'string' ? ev.data : Buffer.from(ev.data).toString('utf8')); } catch { return; }
    if (msg.id && pending.has(msg.id)) {
      const p = pending.get(msg.id);
      pending.delete(msg.id);
      if (msg.error) p.reject(new Error(`${p.method}: CDP error ${msg.error.code} ${msg.error.message}`));
      else p.resolve(msg.result);
    }
  });
  ws.addEventListener('close', () => {
    for (const [, p] of pending) p.reject(new Error(`CDP socket closed while awaiting ${p.method}`));
    pending.clear();
  });
  const openPromise = new Promise((resolve, reject) => {
    ws.addEventListener('open', () => resolve(), { once: true });
    ws.addEventListener('error', (e) => reject(new Error(`WebSocket error: ${e?.message || 'error'}`)), { once: true });
  });
  return {
    async open() { await openPromise; },
    send(method, params = {}) {
      return new Promise((resolve, reject) => {
        const id = ++nextId;
        pending.set(id, { resolve, reject, method });
        try { ws.send(JSON.stringify({ id, method, params })); } catch (e) { pending.delete(id); reject(e); }
      });
    },
    async evaluate(expression, awaitPromise = false) {
      const res = await this.send('Runtime.evaluate', { expression, awaitPromise, returnByValue: true });
      if (res.exceptionDetails) {
        const t = res.exceptionDetails.exception?.description || res.exceptionDetails.text || 'Runtime.evaluate exception';
        throw new Error(`page evaluation threw: ${t}`);
      }
      return res.result ? res.result.value : undefined;
    },
    close() { try { ws.close(); } catch { /* ignore */ } },
  };
}
function sleep(ms) { return new Promise(r => setTimeout(r, ms)); }

function startEncoder(ffmpegBin, mp4Abs, fps) {
  return new Promise((resolve) => {
    const args = [
      '-y', '-hide_banner', '-loglevel', 'error',
      '-f', 'image2pipe', '-c:v', 'png', '-framerate', String(fps), '-i', '-',
      '-an', '-c:v', 'libx264', '-preset', 'veryfast', '-crf', '20',
      '-pix_fmt', 'yuv420p', '-movflags', '+faststart', mp4Abs,
    ];
    let ff;
    try { ff = spawn(ffmpegBin, args, { stdio: ['pipe', 'ignore', 'pipe'] }); }
    catch (e) { resolve({ ok: false, error: `could not spawn ffmpeg '${ffmpegBin}': ${e.message || e}` }); return; }
    let errText = '', closed = false, exitCode = null, closeCb = null;
    ff.stderr.on('data', c => { errText = (errText + c.toString('utf8')).slice(-16384); });
    ff.stdin.on('error', (err) => { errText = (errText + ` stdin-error: ${err.message || err}`).slice(-16384); });
    ff.on('error', (err) => { errText = (errText + ` spawn error: ${err.message || err}`).slice(-16384); });
    ff.on('close', (code) => { closed = true; exitCode = code; if (closeCb) closeCb(code); });
    resolve({
      ok: true, args,
      write: (buf) => new Promise((resWrite) => {
        if (closed) { resWrite(new Error(`ffmpeg closed early (exit ${exitCode}): ${errText.slice(-400)}`)); return; }
        ff.stdin.write(buf, (err) => {
          resWrite(err ? new Error(`ffmpeg stdin write error: ${err.message || err} (${errText.slice(-300)})`) : null);
        });
      }),
      finish: () => new Promise((resFinish) => {
        if (closed) { resFinish({ exitCode, stderr: errText }); return; }
        closeCb = (code) => resFinish({ exitCode: code, stderr: errText });
        try { ff.stdin.end(); } catch { /* ignore */ }
        setTimeout(() => { if (!closed) { try { ff.kill('SIGKILL'); } catch { /* ignore */ } } }, 120000).unref();
      }),
    });
  });
}

function decodeVerifyMp4(ffmpegBin, mp4Abs, w, h) {
  return new Promise((resolve) => {
    let proc;
    try {
      proc = spawn(ffmpegBin, ['-v', 'error', '-i', mp4Abs, '-f', 'rawvideo', '-pix_fmt', 'rgb24', '-'], { stdio: ['ignore', 'pipe', 'pipe'] });
    } catch (e) { resolve({ ok: false, decodedFrames: 0, uniqueFrames: 0, duplicateFrames: 0, reason: `failed to spawn decode ffmpeg: ${e.message || e}` }); return; }
    const frameBytes = w * h * 3;
    const frameBuf = Buffer.allocUnsafe(frameBytes);
    let offset = 0, decoded = 0, uniq = 0, dups = 0, partialBytes = 0, settled = false;
    let prev = null, errText = '';
    const finishOnce = (ok, reason) => {
      if (settled) return;
      settled = true;
      resolve({ ok, decodedFrames: decoded, uniqueFrames: uniq, duplicateFrames: dups, partialBytes, reason: reason || '' });
    };
    proc.stderr.on('data', c => { errText = (errText + c.toString('utf8')).slice(-8192); });
    proc.stdout.on('data', (chunk) => {
      if (settled) return;
      let pos = 0;
      while (pos < chunk.length) {
        const take = Math.min(frameBytes - offset, chunk.length - pos);
        chunk.copy(frameBuf, offset, pos, pos + take);
        offset += take; pos += take;
        if (offset === frameBytes) {
          decoded++;
          if (prev !== null && prev.equals(frameBuf)) dups++; else uniq++;
          if (prev === null) prev = Buffer.allocUnsafe(frameBytes);
          frameBuf.copy(prev);
          offset = 0;
        }
      }
    });
    proc.on('error', (e) => finishOnce(false, `ffmpeg decode error: ${e.message || e}`));
    proc.on('close', (code) => {
      partialBytes = offset;
      if (code !== 0) {
        const snip = errText.replace(/\s+/g, ' ').trim().slice(0, 220);
        finishOnce(false, `ffmpeg decode exited with code ${code}${snip ? ': ' + snip : ''}`);
      } else if (partialBytes !== 0) finishOnce(false, `ffmpeg decode ended mid-frame (${partialBytes} trailing bytes)`);
      else finishOnce(true, '');
    });
  });
}

function measureMp4Info(ffmpegBin, mp4Abs) {
  const r = spawnSync(ffmpegBin, ['-hide_banner', '-i', mp4Abs], { encoding: 'utf8', maxBuffer: 16 * 1024 * 1024, timeout: 60000 });
  const out = `${(r && r.stdout) || ''}\n${(r && r.stderr) || ''}`;
  let fps = 0, duration = 0, pw = 0, ph = 0, pixFmt = '';
  const durMatch = out.match(/Duration:\s*(\d+):(\d+):(\d+(?:\.\d+)?)/);
  if (durMatch) duration = Number(durMatch[1]) * 3600 + Number(durMatch[2]) * 60 + Number(durMatch[3]);
  const vLineIdx = out.indexOf('Video:');
  if (vLineIdx >= 0) {
    const lineEnd = out.indexOf('\n', vLineIdx);
    const line = out.slice(vLineIdx, lineEnd > 0 ? lineEnd : out.length);
    const fpsM = line.match(/,\s*([\d.]+)\s*fps\b/);
    if (fpsM) fps = Number(fpsM[1]);
    const pfM = line.match(/\b(yuv[a-z0-9]+)(?=\(|\)|,|\s)/);
    if (pfM) pixFmt = pfM[1];
    const dimM = line.match(/\b(\d{2,5})x(\d{2,5})\b/);
    if (dimM) { pw = Number(dimM[1]); ph = Number(dimM[2]); }
  }
  return { fps, duration, width: pw, height: ph, pixFmt };
}

function buildContactSheet(ffmpegBin, mp4Abs, capturedFrames, srcW, srcH) {
  const csPath = `${mp4Abs}.contact.jpg`;
  const stepN = capturedFrames > 12 ? Math.ceil(capturedFrames / 12) : 1;
  const cw = 320;
  const ch = Math.max(32, Math.round((320 * srcH) / Math.max(1, srcW)) & ~1);
  const vf = `select='not(mod(n\\,${stepN}))',scale=${cw}:${ch}:force_original_aspect_ratio=decrease,pad=${cw}:${ch}:(ow-iw)/2:(oh-ih)/2:color=black,tile=4x3:padding=4:margin=4:color=black`;
  const r = spawnSync(ffmpegBin, [
    '-y', '-v', 'error', '-i', mp4Abs, '-vf', vf, '-fps_mode', 'passthrough', '-frames:v', '1', '-update', '1', csPath,
  ], { encoding: 'utf8', timeout: 120000 });
  if (r && r.status === 0 && fs.existsSync(csPath) && fs.statSync(csPath).size > 0) return { ok: true, path: csPath, sha256: sha256File(csPath) };
  return { ok: false, reason: `contact sheet generation failed (rc=${r ? r.status : 'err'})` };
}

function extractTimestampedStills(ffmpegBin, mp4Abs, dirAbs, simSeconds) {
  try { fs.mkdirSync(dirAbs, { recursive: true }); } catch (e) { return { ok: false, reason: `could not create stills dir: ${e.message}`, stills: [], problems: [String(e.message)] }; }
  const stills = [], problems = [];
  for (let k = 0; k < 8; k++) {
    const ss = ((k * simSeconds) / 8).toFixed(2);
    const fp = path.join(dirAbs, `still_${String(k).padStart(2, '0')}_t${ss}s.png`);
    const r = spawnSync(ffmpegBin, ['-y', '-v', 'error', '-ss', ss, '-i', mp4Abs, '-frames:v', '1', fp], { encoding: 'utf8', timeout: 60000 });
    if (r && r.status === 0 && fs.existsSync(fp) && fs.statSync(fp).size > 0) stills.push({ kind: 'frames', path: fp, sha256: sha256File(fp) });
    else problems.push(`timestamped still at ${ss}s failed`);
  }
  return { ok: stills.length === 8, stills, problems };
}

async function main() {
  const cfg = parseArgs(process.argv.slice(2));
  // Validate everything & compute hashes BEFORE any mkdir / Chrome / ffmpeg spawn (0 files on config error).
  if (!fs.existsSync(path.join(cfg.distAbs, 'index.html'))) configError(`built dist/index.html not found at ${path.join(cfg.distAbs, 'index.html')}`);
  const chromeBin = cfg.chrome || detectChrome();
  if (!chromeBin) configError('Chrome/Chromium binary not found (pass --chrome BIN or set CHROME_PATH)');
  if (cfg.ffmpeg.includes('/') && !fs.existsSync(cfg.ffmpeg)) configError(`ffmpeg binary not found at ${cfg.ffmpeg}`);
  if (cfg.traceBundleAbs && !fs.existsSync(cfg.traceBundleAbs)) configError(`--trace-bundle file not found at ${cfg.traceBundleAbs}`);

  const assetHashes = assetHashesMap(cfg.repoRootAbs);
  let repoSha = gitOut(['rev-parse', 'HEAD'], cfg.repoRootAbs) || '';
  let dirtyWorktree = false, dirtyWorktreeKnown = false;
  if (/^[0-9a-f]{40}$/.test(repoSha)) {
    const st = gitOut(['status', '--porcelain', '--untracked-files=no'], cfg.repoRootAbs);
    if (st !== null) { dirtyWorktree = st.length > 0; dirtyWorktreeKnown = true; }
  } else {
    repoSha = sha256Buffer(Buffer.from(Object.values(assetHashes).join('|') || 'spectator-demo')).slice(0, 40);
  }

  for (const f of [cfg.mp4Abs, cfg.manifestAbs, cfg.traceAbs, cfg.eventAbs, cfg.frameTraceAbs]) {
    fs.mkdirSync(path.dirname(f), { recursive: true });
  }

  let ws = null, chrome = null, server = null, encoder = null, userDataDir = '';
  const missing = [];
  let simTicks = 0, capturedFrames = 0, simTraceText = '', eventTraceText = '', frameTraceText = '';
  let simTraceSha256 = '', eventTraceSha256 = '';
  let matchClockRunningSeconds = 0, quarter = 1, clockSecondsRemaining = 0, firstLiveTick = -1;
  let meanOnFieldPlayers = 0, finalPhase = '', teamsNames = [], quarterSecondsSetting = 0;
  let phaseScoreHome = { goals: 0, behinds: 0 }, phaseScoreAway = { goals: 0, behinds: 0 };
  let rendererStr = 'unavailable', mode = 'software';
  let measuredFps = 0, videoDuration = 0, pixFmt = '', pixW = 0, pixH = 0;
  let decodedFrames = 0, uniqueFrames = 0, duplicateFrames = 0, mp4Sha256 = '';
  let contactSheetPath = '', contactSheetSha = '', stillArtifacts = [];
  let wallSeconds = 0, attractRestarts = 0, spectatorFrames = 0, urlQuerySeen = '?ab=1', attractFlagTrueAllTicks = true, simReplacedFlag = false;
  const expectedEncodedFrames = cfg.expectedFrames;
  const runStartWall = Date.now();

  try {
    const traceBundleSrc = buildTraceBundle(cfg);
    const srv = await startStaticServer(cfg.distAbs);
    server = srv.server;
    // EXACT plain ?ab=1 query — no drive=manual, no recordMatch, no lod/post overrides.
    const pageUrl = `http://127.0.0.1:${srv.port}/?ab=1`;

    encoder = await startEncoder(cfg.ffmpeg, cfg.mp4Abs, cfg.fps);
    if (!encoder.ok) throw new Error(encoder.error);

    userDataDir = fs.mkdtempSync(path.join(os.tmpdir(), 'afl-spec-rec-chrome-'));
    const outFd = fs.openSync(path.join(userDataDir, 'chrome.out'), 'w');
    const errFd = fs.openSync(path.join(userDataDir, 'chrome.err'), 'w');
    try {
      chrome = spawn(chromeBin, [
        '--no-sandbox', '--disable-setuid-sandbox', '--no-zygote', '--disable-dev-shm-usage',
        '--use-gl=angle', '--use-angle=swiftshader', '--enable-unsafe-swiftshader',
        '--ignore-gpu-blocklist', '--disable-gpu-sandbox',
        `--window-size=${cfg.width},${cfg.height}`,
        '--force-device-scale-factor=1', '--remote-debugging-port=0', '--remote-allow-origins=*',
        '--no-first-run', '--no-default-browser-check',
        '--disable-background-timer-throttling', '--disable-renderer-backgrounding',
        `--user-data-dir=${userDataDir}`, 'about:blank',
      ], { detached: true, stdio: ['ignore', outFd, errFd], env: process.env });
    } finally { fs.closeSync(outFd); fs.closeSync(errFd); }

    let chromePort = null;
    const tChrome0 = Date.now();
    while (Date.now() - tChrome0 < 90000) {
      if (chrome.exitCode !== null) throw new Error(`Chrome exited with code ${chrome.exitCode} before DevTools became ready`);
      try {
        const txt = fs.readFileSync(path.join(userDataDir, 'DevToolsActivePort'), 'utf8');
        const p = Number(txt.split('\n')[0].trim());
        if (Number.isInteger(p) && p > 0) { chromePort = p; break; }
      } catch { /* not written yet */ }
      await sleep(150);
    }
    if (!chromePort) throw new Error('Chrome DevTools port was not announced within 90s');

    let pageWsUrl = null;
    for (let tries = 0; tries < 120 && !pageWsUrl; tries++) {
      try {
        const res = await fetch(`http://127.0.0.1:${chromePort}/json/list`);
        const list = await res.json();
        const page = Array.isArray(list) ? list.find(x => x.type === 'page' && x.webSocketDebuggerUrl) : null;
        if (page) pageWsUrl = page.webSocketDebuggerUrl;
      } catch { /* retry */ }
      if (!pageWsUrl) await sleep(200);
    }
    if (!pageWsUrl) throw new Error('Could not get page target webSocketDebuggerUrl from Chrome');

    const cdp = createCdp(pageWsUrl);
    ws = cdp;
    await cdp.open();
    await cdp.send('Page.enable');
    await cdp.send('Runtime.enable');
    // Manual RAF queue installed before game scripts run so 0 game frames elapse until we pump.
    await cdp.send('Page.addScriptToEvaluateOnNewDocument', {
      source: `
        (function() {
          window.__rafQ = [];
          window.requestAnimationFrame = function(cb) { window.__rafQ.push(cb); return window.__rafQ.length; };
          window.cancelAnimationFrame = function(id) {};
          window.__pumpOneRaf = function(tMs) {
            var q = window.__rafQ;
            if (!q.length) throw new Error('manual RAF queue is empty at tMs=' + tMs);
            var cb = q.shift();
            cb(tMs);
          };
        })();
      `,
    });
    await cdp.send('Emulation.setDeviceMetricsOverride', { width: cfg.width, height: cfg.height, deviceScaleFactor: 1, mobile: false });
    await cdp.send('Page.navigate', { url: pageUrl });

    const tNav0 = Date.now();
    let hooked = false;
    while (Date.now() - tNav0 < 120000) {
      if (chrome.exitCode !== null) throw new Error(`Chrome exited during page load (code ${chrome.exitCode})`);
      const readyState = await cdp.evaluate(`(function() {
        var g = window.__ard && window.__ard.game;
        return !!(g && g.demoSim && window.__rafQ && window.__rafQ.length > 0);
      })()`);
      if (readyState) { hooked = true; break; }
      await sleep(250);
    }
    if (!hooked) throw new Error('?ab=1 demoSim and queued game RAF callback were not ready within 120s');

    // Wrap demoSim.update read-only (passes dt & intent unchanged to original, returns original return value)
    // before pumping ANY game RAF callback so tick 1 is captured. Never restarts or re-seeds demoSim.
    const initInfo = await cdp.evaluate(`(function(traceSrc) {
      (0, eval)(traceSrc);
      var g = window.__ard.game;
      var sim = g.demoSim;
      var s = sim.state;
      var gl = g.world.renderer.getContext();
      var dbg = gl.getExtension('WEBGL_debug_renderer_info');
      var rendererStr = String(dbg ? gl.getParameter(dbg.UNMASKED_RENDERER_WEBGL) : gl.getParameter(gl.RENDERER));
      var mode = /swiftshader|llvmpipe|softpipe|software/i.test(rendererStr) ? 'software' : 'gpu';
      var origUpdate = sim.update;
      var R = window.__SPEC_REC = {
        simTicks: 0, simLines: [], eventLines: [], frameLines: [],
        simHash: new window.__PT.Sha256(), eventHash: new window.__PT.Sha256(),
        clockRunSec: 0, firstLiveTick: -1, onFieldTicksSum: 0,
        attractRestarts: 0, nonAttractTicks: 0, simReplaced: false, targetSim: sim,
      };
      sim.update = function(dt, intent) {
        var prevClock = this.state.clock.secondsRemaining;
        var prevQuarter = this.state.clock.quarter;
        var events = origUpdate.call(this, dt, intent);
        R.simTicks++;
        var st = this.state;
        var cn = st.clock;
        if (R.firstLiveTick < 0 && st.phase === 'live') R.firstLiveTick = R.simTicks;
        R.onFieldTicksSum += st.players.reduce(function(acc, pl) { return acc + (pl.onBench ? 0 : 1); }, 0);
        if (st.clock.quarter === prevQuarter && prevClock >= cn.secondsRemaining && prevClock - cn.secondsRemaining < 1) {
          R.clockRunSec += prevClock - cn.secondsRemaining;
        }
        var gpair = [st.scores[0].goals, st.scores[1].goals];
        var bpair = [st.scores[0].behinds, st.scores[1].behinds];
        var line = window.__PT.formatAussieTickLine(R.simTicks, st);
        R.simLines.push(line);
        R.simHash.update(line + '\\n');
        for (var i = 0; i < (events ? events.length : 0); i++) {
          var eline = window.__PT.formatAussieEventLine(R.simTicks, events[i], gpair, bpair);
          R.eventLines.push(eline);
          R.eventHash.update(eline + '\\n');
        }
        return events;
      };
      if (typeof g.startAttract === 'function') {
        var origSA = g.startAttract.bind(g);
        g.startAttract = function() { R.attractRestarts++; return origSA(); };
      }
      g.lastTime = ${T0_MS};
      g.dropResumeDt = false;
      return {
        renderer: rendererStr, mode: mode, seed: s.settings.seed, attract: sim.attract,
        phase: g.phase, simIsNull: g.sim === null, quarterSecondsSetting: s.settings.quarterSeconds,
        teams: [g.teamsForDemo().home.name, g.teamsForDemo().away.name],
        urlSearch: window.location.search, rafQ: window.__rafQ.length
      };
    })(${JSON.stringify(traceBundleSrc)})`);

    urlQuerySeen = String(initInfo.urlSearch || '');
    quarterSecondsSetting = initInfo.quarterSecondsSetting;
    teamsNames = initInfo.teams || [];
    rendererStr = String(initInfo.renderer || '');
    mode = initInfo.mode === 'software' ? 'software' : 'gpu';
    if (urlQuerySeen !== '?ab=1') missing.push(`expected exact URL query '?ab=1', page reports '${urlQuerySeen}'`);
    if (initInfo.attract !== true) missing.push('demoSim.attract is not true on plain ?ab=1');

    const recT0 = Date.now();
    const stepMs = 1000 / cfg.fps;
    for (let f = 0; f < expectedEncodedFrames; f++) {
      if ((Date.now() - recT0) / 1000 > cfg.maxWallSeconds) {
        missing.push(`recording loop hit wall ceiling ${cfg.maxWallSeconds}s after frame ${f}`);
        break;
      }
      const tMs = T0_MS + (f + 1) * stepMs;
      const stepRes = await cdp.evaluate(`(function() {
        var R = window.__SPEC_REC;
        if (!R) return { error: 'missing __SPEC_REC' };
        window.__pumpOneRaf(${tMs});
        var g = window.__ard.game;
        if (g.demoSim !== R.targetSim) R.simReplaced = true;
        var cam = g.world.camera;
        var e = cam.matrixWorld.elements;
        var fx = -e[8], fy = -e[9], fz = -e[10];
        var fl = Math.hypot(fx, fy, fz) || 1;
        fx /= fl; fy /= fl; fz /= fl;
        var bp = g.ballMesh.position;
        var st = R.targetSim.state;
        R.frameLines.push(JSON.stringify({
          frame: ${f}, tick: R.simTicks, simTime: +(R.simTicks / 60).toFixed(6),
          camPos: [+cam.position.x.toFixed(4), +cam.position.y.toFixed(4), +cam.position.z.toFixed(4)],
          camTarget: [+(cam.position.x + fx * 20).toFixed(4), +(cam.position.y + fy * 20).toFixed(4), +(cam.position.z + fz * 20).toFixed(4)],
          fovy: cam.fov,
          ballRender: [+bp.x.toFixed(4), +bp.y.toFixed(4), +bp.z.toFixed(4)],
          phase: st.phase, view: String(g.broadcast.view || ''), context: String(g.spectatorContextName || ''),
          hudVisible: (function() { var h = document.getElementById('hud'); return !!h && !h.classList.contains('hidden'); })()
        }));
        var gl = g.world.renderer.getContext();
        gl.finish();
        return { simTicks: R.simTicks, attract: R.targetSim.attract, specCtx: String(g.spectatorContextName || ''), phaseG: g.phase };
      })()`);
      if (!stepRes || stepRes.error) throw new Error(`frame ${f} RAF pump failed: ${JSON.stringify(stepRes)}`);
      if (stepRes.attract !== true) attractFlagTrueAllTicks = false;
      if (stepRes.context !== '') spectatorFrames++;
      const shot = await cdp.send('Page.captureScreenshot', { format: 'png' });
      if (!shot || !shot.data) throw new Error('Page.captureScreenshot returned no PNG data');
      const wErr = await encoder.write(Buffer.from(shot.data, 'base64'));
      if (wErr) throw wErr;
      capturedFrames++;
      if (f % 60 === 59) {
        const tDone = f + 1;
        process.stdout.write(`[spectator-demo ${cfg.width}x${cfg.height}@${cfg.fps}] frame ${tDone}/${expectedEncodedFrames} simTicks=${stepRes.simTicks} wall=${((Date.now() - recT0) / 1000).toFixed(1)}s\n`);
      }
    }
    wallSeconds = (Date.now() - recT0) / 1000;

    const fin = await cdp.evaluate(`(function() {
      var R = window.__SPEC_REC;
      var st = R.targetSim.state;
      return {
        simTicks: R.simTicks, simTraceSha256: R.simHash.hex(), eventTraceSha256: R.eventHash.hex(),
        simLines: R.simLines, eventLines: R.eventLines, frameLines: R.frameLines,
        clockRunSec: R.clockRunSec, firstLiveTick: R.firstLiveTick,
        meanOnField: R.simTicks > 0 ? R.onFieldTicksSum / R.simTicks : 0,
        attractRestarts: R.attractRestarts, simReplaced: R.simReplaced,
        quarter: st.clock.quarter, clockRemaining: st.clock.secondsRemaining, phase: st.phase,
        scoresHome: st.scores[0], scoresAway: st.scores[1],
        finalSeed: st.settings.seed, demoTime: window.__ard.game.demoTime
      };
    })()`);

    simTicks = fin.simTicks;
    simTraceText = fin.simLines.length ? fin.simLines.join('\n') + '\n' : '';
    eventTraceText = fin.eventLines.length ? fin.eventLines.join('\n') + '\n' : '';
    frameTraceText = fin.frameLines.length ? fin.frameLines.join('\n') + '\n' : '';
    simTraceSha256 = fin.simTraceSha256;
    eventTraceSha256 = fin.eventTraceSha256;
    matchClockRunningSeconds = Number(fin.clockRunSec.toFixed(4));
    quarter = fin.quarter;
    clockSecondsRemaining = Number(fin.clockRemaining.toFixed(3));
    firstLiveTick = fin.firstLiveTick;
    meanOnFieldPlayers = Number(fin.meanOnField || 0);
    finalPhase = String(fin.phase || '');
    phaseScoreHome = fin.scoresHome || phaseScoreHome;
    phaseScoreAway = fin.scoresAway || phaseScoreAway;
    attractRestarts = fin.attractRestarts;
    simReplacedFlag = !!fin.simReplaced;
    if (attractRestarts > 0) missing.push(`demoSim restarted via startAttract ${attractRestarts} times during recording`);
    if (fin.simReplaced) missing.push('demoSim instance was replaced during recording');
    if (simTicks !== cfg.targetTicks) missing.push(`simTicks ${simTicks} != requested ${cfg.targetTicks} (attract flag held all ticks=${attractFlagTrueAllTicks}, simSeed=${fin.finalSeed})`);

    fs.writeFileSync(cfg.traceAbs, simTraceText);
    fs.writeFileSync(cfg.eventAbs, eventTraceText);
    fs.writeFileSync(cfg.frameTraceAbs, frameTraceText);
    if (simTraceSha256 !== sha256File(cfg.traceAbs)) missing.push('sim trace sidecar sha256 does not match browser hash');
    if (eventTraceSha256 !== sha256File(cfg.eventAbs)) missing.push('event trace sidecar sha256 does not match browser hash');
  } catch (err) {
    missing.push(`recording runtime failure after ${simTicks}/${cfg.targetTicks} sim ticks (${capturedFrames} frames captured): ${String(err?.message || err).slice(0, 380)}`);
    wallSeconds = wallSeconds || (Date.now() - runStartWall) / 1000;
  } finally {
    if (ws) ws.close();
    if (chrome && chrome.pid) {
      try { process.kill(-chrome.pid, 'SIGKILL'); } catch { try { chrome.kill('SIGKILL'); } catch { /* ignore */ } }
    }
    if (server) {
      try { server.closeAllConnections?.(); } catch { /* ignore */ }
      try { server.close(); } catch { /* ignore */ }
    }
    if (userDataDir) { try { fs.rmSync(userDataDir, { recursive: true, force: true }); } catch { /* best effort */ } }
  }

  let ffExit = encoder && encoder.ok ? 0 : -1, ffStderr = '';
  if (encoder && encoder.ok) {
    const finRes = await encoder.finish();
    ffExit = finRes.exitCode === null ? -1 : finRes.exitCode;
    ffStderr = String(finRes.stderr || '');
  }
  if (ffExit !== 0) missing.push(`ffmpeg encoder exited with status ${ffExit}${ffStderr ? ': ' + ffStderr.slice(0, 200) : ''}`);
  if (simTicks < cfg.targetTicks && !missing.some(m => m.startsWith('simTicks '))) missing.push(`only ${simTicks} of ${cfg.targetTicks} requested sim ticks recorded`);
  if (capturedFrames === 0) missing.push('0 rendered frames were captured before failure');

  if (fs.existsSync(cfg.traceAbs)) {
    try {
      if (!isHex64(simTraceSha256)) simTraceSha256 = sha256File(cfg.traceAbs);
      if (!isHex64(eventTraceSha256) && fs.existsSync(cfg.eventAbs)) eventTraceSha256 = sha256File(cfg.eventAbs);
    } catch { /* handled below */ }
  }

  if (fs.existsSync(cfg.mp4Abs) && fs.statSync(cfg.mp4Abs).size > 0) {
    mp4Sha256 = sha256File(cfg.mp4Abs);
    const info = measureMp4Info(cfg.ffmpeg, cfg.mp4Abs);
    measuredFps = info.fps; videoDuration = info.duration; pixFmt = info.pixFmt; pixW = info.width; pixH = info.height;
    if (capturedFrames > 0) {
      const dec = await decodeVerifyMp4(cfg.ffmpeg, cfg.mp4Abs, cfg.width, cfg.height);
      decodedFrames = dec.decodedFrames; uniqueFrames = dec.uniqueFrames; duplicateFrames = dec.duplicateFrames;
      if (!dec.ok) missing.push(`MP4 decode-verify failed after ${decodedFrames} of ${capturedFrames} frames${dec.reason ? ': ' + dec.reason : ''}`);
      else {
        if (decodedFrames !== capturedFrames) missing.push(`MP4 decodes to ${decodedFrames} frames, expected ${capturedFrames} captured`);
        if (pixW !== cfg.width || pixH !== cfg.height) missing.push(`decoded dimensions ${pixW}x${pixH} != ${cfg.width}x${cfg.height}`);
        if (pixFmt !== 'yuv420p') missing.push(`MP4 pixel format is '${pixFmt || '(unknown)'}', expected yuv420p`);
      }
      if (capturedFrames !== expectedEncodedFrames) missing.push(`captured ${capturedFrames} frames != expected ${expectedEncodedFrames}`);
      if (missing.length === 0 && Math.abs(measuredFps - cfg.fps) > 0.05) missing.push(`actual encoded fps ${measuredFps} differs from requested ${cfg.fps}`);
    }
  } else if (missing.length === 0) missing.push('MP4 output file is missing or empty');

  if (Object.keys(assetHashes).length === 0) missing.push('assetHashes is empty (no tracked GLB assets hashed)');

  if (cfg.contactSheet) {
    if (fs.existsSync(cfg.mp4Abs) && capturedFrames > 0) {
      const cs = buildContactSheet(cfg.ffmpeg, cfg.mp4Abs, capturedFrames, cfg.width, cfg.height);
      if (cs.ok) { contactSheetPath = cs.path; contactSheetSha = cs.sha256; }
      else missing.push(cs.reason);
    } else missing.push('requested --record-contact-sheet could not run (0 MP4 frames)');
  }
  if (cfg.stillsDirAbs) {
    if (fs.existsSync(cfg.mp4Abs) && capturedFrames > 0) {
      const st = extractTimestampedStills(cfg.ffmpeg, cfg.mp4Abs, cfg.stillsDirAbs, cfg.targetTicks / 60);
      stillArtifacts = st.stills;
      for (const p of st.problems || []) missing.push(p);
    } else missing.push('requested --record-frames could not extract stills (0 MP4 frames)');
  }

  const simSec = simTicks / 60;
  const uniqueCadenceFps = simSec > 0 ? uniqueFrames / simSec : 0;
  const commandStr = process.argv.map(a => (/[\s"]/.test(a) ? JSON.stringify(a) : a)).join(' ');

  function buildManifest(completeFlag, exitCodeFlag, missList) {
    const artifacts = [{ kind: 'video', path: cfg.mp4Abs, ...(mp4Sha256 ? { sha256: mp4Sha256 } : {}) }];
    if (isHex64(simTraceSha256) && fs.existsSync(cfg.traceAbs) && fs.existsSync(cfg.eventAbs)) {
      artifacts.push({ kind: 'report', path: cfg.traceAbs, sha256: simTraceSha256 });
      artifacts.push({ kind: 'report', path: cfg.eventAbs, sha256: eventTraceSha256 });
      artifacts.push({ kind: 'report', path: cfg.frameTraceAbs, sha256: sha256File(cfg.frameTraceAbs) });
    }
    if (contactSheetPath && contactSheetSha) artifacts.push({ kind: 'frames', path: contactSheetPath, sha256: contactSheetSha });
    for (const s of stillArtifacts) artifacts.push(s);
    return {
      schemaVersion: 1,
      repoSha, dirtyWorktree, dirtyWorktreeKnown,
      sport: 'aussie-rules-3d',
      scenarioId: 'ai-vs-ai-plain-ab1-spectator-demo',
      cameraPathId: `plain-ab1:${urlQuerySeen}`,
      cameraPolicy: urlQuerySeen === '?ab=1' ? 'plain-ab1' : urlQuerySeen,
      mode, renderer: rendererStr,
      device: { name: mode === 'software' ? `software renderer (${rendererStr.slice(0, 80)})` : 'host GPU WebGL2', driver: 'WebGL via Chromium ANGLE' },
      seed: 0x5eed5eed,
      attractSimSeed: 0x5eed5eed,
      quarterSecondsSetting,
      aiVsAi: true, humanInputs: false,
      simTicks, requestedSimTicks: cfg.targetTicks,
      simulatedMatchSeconds: simSec, requestedSimSeconds: cfg.targetTicks / 60,
      matchClockSeconds: matchClockRunningSeconds, quarter, clockSecondsRemaining,
      durationSeconds: simSec, videoDurationSeconds: videoDuration,
      wallClockSeconds: Number(wallSeconds.toFixed(3)),
      width: cfg.width, height: cfg.height,
      requestedFps: cfg.fps, actualEncodedFps: measuredFps,
      ticksPerFrame: cfg.ticksPerFrame, simHz: 60, clockSpeedMultiplier: 1,
      expectedEncodedFrames, capturedFrames, decodedFrames, uniqueFrames, duplicateFrames, uniqueCadenceFps,
      uniqueFrameMethod: UNIQUE_METHOD,
      pixelFormat: pixFmt || 'yuv420p',
      simTraceSha256, eventTraceSha256,
      tracePath: cfg.traceAbs, eventTracePath: cfg.eventAbs, frameTracePath: cfg.frameTraceAbs,
      traceHashMethod: 'simTraceSha256=sha256(.trace.jsonl UTF-8 bytes, 1 JSON line per 60Hz demoSim.update tick); eventTraceSha256=sha256(.events.jsonl UTF-8 bytes, MatchEvent[] returned by demoSim.update)',
      preparationIncluded: false, matchStartFrame: 0, matchStartTick: 0,
      continuousUnedited: true, replaysIncluded: false,
      complete: completeFlag, exitCode: exitCodeFlag,
      humanReview: 'pending', humanReviewApproved: false,
      buildFlags: `vite production dist build; browser WebGL rendered by Chromium ANGLE (see renderer); exact URL query '${urlQuerySeen}' (default lod/post settings); manual RAF fixed clock T0=${T0_MS}ms, tMs=T0+(f+1)*(${1000}/fps)`,
      urlQuery: urlQuerySeen,
      lod: 'default (URL has no lod parameter)',
      post: 'default (URL has no post parameter)',
      teams: teamsNames,
      firstLiveTick, meanOnFieldPlayers: Number(meanOnFieldPlayers.toFixed(4)),
      finalPhase, finalScore: { home: phaseScoreHome, away: phaseScoreAway },
      attractRestarts, simReplaced: simReplacedFlag,
      spectatorFramesWithContextLabel: spectatorFrames,
      command: commandStr, argv: process.argv.slice(2),
      captureToolVersion: TOOL_VERSION,
      assetHashes,
      artifacts,
      contactSheetPath,
      missing: [...missList],
    };
  }

  const complete0 = missing.length === 0;
  let manifest = buildManifest(complete0, complete0 ? 0 : 1, missing);
  const schema = loadCaptureSchema();
  let vr = validateCaptureManifest(manifest, { schema, requireComplete: manifest.complete });
  if (!vr.ok) {
    for (const e of vr.errors) missing.push(`manifest validation: ${e}`);
    manifest = buildManifest(false, 1, missing);
    vr = validateCaptureManifest(manifest, { schema, requireComplete: false });
  }
  fs.writeFileSync(cfg.manifestAbs, JSON.stringify(manifest, null, 2) + '\n');
  process.stdout.write(
    `SPECTATOR_DEMO_RECORD_RESULT: complete=${manifest.complete} simTicks=${simTicks}/${cfg.targetTicks} ` +
    `frames=${capturedFrames} decoded=${decodedFrames} unique=${uniqueFrames} dup=${duplicateFrames} ` +
    `encFps=${measuredFps} simTraceSha256=${simTraceSha256.slice(0, 16)}... mp4=${cfg.mp4Abs} manifest=${cfg.manifestAbs}\n`
  );
  return manifest.exitCode;
}

main().then(code => process.exit(code)).catch(err => {
  process.stderr.write(`record_spectator_demo.mjs fatal: ${String(err?.stack || err)}\n`);
  process.exit(1);
});
