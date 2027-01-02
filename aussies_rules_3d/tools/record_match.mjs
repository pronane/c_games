#!/usr/bin/env node
/**
 * Deterministic AI-vs-AI match recorder for Aussie Rules 3D (#1030).
 * Plain Node ESM — no npm packages needed (Node >= 22 native fetch + WebSocket),
 * plus `ffmpeg` with libx264 (on PATH, via $FFMPEG, or --ffmpeg BIN).
 *
 * Contract (aligned with Gaelic Football 3D and Hurling 3D `--record-match`):
 *  - Config errors -> stderr contains `RECORD_MATCH_CONFIG_ERROR`, exit code 2,
 *    ZERO files and ZERO directories created (validated BEFORE any mkdir/Chrome/ffmpeg spawn).
 *  - AI-vs-AI in browser via `?ab=1&drive=manual&recordMatch=1&lod=...` ->
 *    `window.__matchRecording`: fresh MatchSim with `attract=true` BEFORE `sim.start()`,
 *    `sim.update(SPORTS_FIXED_DT, emptyHumanIntent())` once per 1/60s tick, shipped
 *    `AFL_SETTINGS` quarter length (game clock speed never changed). 36 on-field players.
 *  - One real captured framebuffer PNG per capture frame is piped to ffmpeg via
 *    `image2pipe` (no padded/duplicated frames). Simulation advances `60/fps` ticks
 *    between captured frames so requested sim seconds or ticks always complete.
 *  - Continuous unedited MP4 is the source evidence (`continuousUnedited: true`).
 *  - `simTraceSha256` and `eventTraceSha256` hash per-SIM-TICK JSONL traces and are
 *    verified against sha256 of the sidecar files written to disk.
 *  - Runtime/ffmpeg/Chrome/disk/wall-ceiling failure: close ffmpeg stdin cleanly so
 *    partial MP4 (if any frames were encoded) is finalized, write manifest with
 *    `complete:false`, non-empty specific `missing[]`, `humanReview:"pending"`,
 *    `humanReviewApproved:false`, and exit code 1.
 *
 * Usage (after `cd aussies_rules_3d && npm run build` on a clean checkout):
 *   node tools/record_match.mjs --record-match /tmp/afl.mp4 --record-seconds 60 --record-fps 15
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
const TOOL_VERSION = 'aussie-match-recorder/1.0';
const UNIQUE_METHOD =
  'decode MP4 via ffmpeg (-v error -i mp4 -f rawvideo -pix_fmt rgb24 -) to raw rgb24; frame 0 is unique; frame i>0 is a duplicate iff its raw rgb24 bytes are byte-identical to frame i-1; uniqueFrames + duplicateFrames == decodedFrames';

const USAGE = `Usage: node tools/record_match.mjs --record-match out.mp4 [options]
Options:
  --record-seconds N          Simulation duration in seconds (default 60 if neither duration flag is given)
  --record-ticks N            Simulation duration in 60Hz ticks (XOR --record-seconds)
  --record-fps N              Capture fps; must divide 60 (default 15 -> ticksPerFrame = 60/fps = 4)
  --seed N                    PRNG seed (0..4294967295, default 20261030)
  --record-width W            Positive even width 64..7680 (default 1280)
  --record-height H           Positive even height 64..4320 (default 720)
  --record-camera VIEW        broadcast | wing | behind | aerial | tactical (default broadcast)
  --record-max-wall-seconds N Safety ceiling on recording-loop wall seconds (default 21600)
  --record-max-ticks N        Safety ceiling on requested sim ticks (default 10800000)
  --record-min-free-mb MB     Minimum free disk space during recording (default 64)
  --record-wall-delay-ms N    Extra wall delay after each capture frame (invariance testing; default 0)
  --manifest PATH             Sidecar manifest path (default <mp4>.manifest.json)
  --trace-out PATH            Per-sim-tick trace JSONL (default <mp4>.trace.jsonl)
  --record-event-trace PATH   Per-tick event trace JSONL (default <mp4>.events.jsonl)
  --record-frame-trace PATH   Per-captured-frame trace JSONL (default <mp4>.frames.jsonl)
  --record-contact-sheet      Also write <mp4>.contact.jpg contact sheet via ffmpeg tile filter
  --record-frames DIR         Also extract 8 timestamped PNG stills into DIR from the unedited MP4
  --dist DIR                  Built Aussie dist/ folder to serve (default aussies_rules_3d/dist)
  --lod QUALITY               LOD query for page: performance | high | ultra (default performance; fastest on software)
  --post on|off               Postprocessing stack via game's built-in ?post= flag (default off for software speed)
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
  if (argv.includes('--help') || argv.includes('-h')) {
    process.stdout.write(USAGE);
    process.exit(0);
  }
  const valMap = {
    '--record-match': 'mp4',
    '--record-seconds': 'secondsRaw',
    '--record-ticks': 'ticksRaw',
    '--record-fps': 'fpsRaw',
    '--seed': 'seedRaw',
    '--record-width': 'widthRaw',
    '--record-height': 'heightRaw',
    '--record-camera': 'cameraView',
    '--camera-view': 'cameraView',
    '--record-max-wall-seconds': 'maxWallRaw',
    '--record-max-ticks': 'maxTicksRaw',
    '--record-min-free-mb': 'minFreeRaw',
    '--record-wall-delay-ms': 'wallDelayRaw',
    '--manifest': 'manifestPath',
    '--trace-out': 'tracePath',
    '--record-event-trace': 'eventPath',
    '--record-frame-trace': 'frameTracePath',
    '--dist': 'distDir',
    '--lod': 'lod',
    '--post': 'post',
    '--ffmpeg': 'ffmpegBin',
    '--chrome': 'chromeBin',
    '--record-frames': 'stillsDir',
  };
  const out = { contactSheet: false, wallDelayMs: 0, minFreeMb: 64 };
  for (let i = 0; i < argv.length; i++) {
    const a = argv[i];
    if (a === '--record-contact-sheet') { out.contactSheet = true; continue; }
    const key = valMap[a];
    if (!key) configError(`unknown argument ${a}`);
    if (i + 1 >= argv.length || argv[i + 1] === '') configError(`${a} requires a non-empty argument`);
    out[key] = argv[++i];
  }

  if (!out.mp4) configError('--record-match <out.mp4> is required');
  out.lod = out.lod ?? 'performance';
  if (!['performance', 'high', 'ultra'].includes(out.lod)) configError(`--lod must be performance, high or ultra (got ${out.lod})`);
  out.post = out.post ?? 'off';
  if (!['on', 'off'].includes(out.post)) configError(`--post must be on or off (got ${out.post})`);

  const width = out.widthRaw !== undefined ? strictIntArg(out.widthRaw) : 1280;
  const height = out.heightRaw !== undefined ? strictIntArg(out.heightRaw) : 720;
  if (width === null || width < 64 || width > 7680 || width % 2 !== 0) {
    configError(`--record-width must be a positive even integer in [64, 7680] (got ${out.widthRaw})`);
  }
  if (height === null || height < 64 || height > 4320 || height % 2 !== 0) {
    configError(`--record-height must be a positive even integer in [64, 4320] (got ${out.heightRaw})`);
  }

  const fps = out.fpsRaw !== undefined ? strictIntArg(out.fpsRaw) : 15;
  if (fps === null || fps < 1 || fps > 60 || 60 % fps !== 0) {
    configError(`--record-fps must be an integer that divides 60 exactly (1,2,3,4,5,6,10,12,15,20,30,60); got ${out.fpsRaw}`);
  }

  const seed = out.seedRaw !== undefined ? strictIntArg(out.seedRaw) : 20261030;
  if (seed === null || seed < 0 || seed > 0xffffffff) configError(`--seed must be an integer in [0, 4294967295] (got ${out.seedRaw})`);

  if (out.secondsRaw !== undefined && out.ticksRaw !== undefined) {
    configError('use either --record-seconds OR --record-ticks, not both');
  }
  let targetTicks;
  if (out.ticksRaw !== undefined) {
    targetTicks = strictIntArg(out.ticksRaw);
    if (targetTicks === null || targetTicks < 1) configError(`--record-ticks must be a positive integer (got ${out.ticksRaw})`);
  } else {
    const secs = out.secondsRaw !== undefined ? strictPosNumArg(out.secondsRaw) : 60;
    if (secs === null) configError(`--record-seconds must be a positive finite number (got ${out.secondsRaw})`);
    targetTicks = Math.round(secs * 60);
    if (targetTicks < 1) configError('requested --record-seconds rounds to 0 sim ticks');
  }

  const maxTicks = out.maxTicksRaw !== undefined ? strictIntArg(out.maxTicksRaw) : 10_800_000;
  if (maxTicks === null || maxTicks < 1) configError('--record-max-ticks must be an integer >= 1');
  if (targetTicks > maxTicks) configError(`requested ${targetTicks} ticks exceeds --record-max-ticks safety ceiling ${maxTicks}`);

  const maxWallSeconds = out.maxWallRaw !== undefined ? strictPosNumArg(out.maxWallRaw) : 21600;
  if (maxWallSeconds === null) configError('--record-max-wall-seconds must be a positive number');
  const minFreeMb = out.minFreeRaw !== undefined
    ? (typeof out.minFreeRaw === 'string' && /^\d+(\.\d+)?$/.test(out.minFreeRaw) ? Number(out.minFreeRaw) : NaN)
    : 64;
  if (!Number.isFinite(minFreeMb) || minFreeMb < 0) configError('--record-min-free-mb must be a finite number >= 0');
  const wallDelayMs = out.wallDelayRaw !== undefined ? strictIntArg(out.wallDelayRaw) : 0;
  if (wallDelayMs === null || wallDelayMs < 0 || wallDelayMs > 600000) configError('--record-wall-delay-ms must be an integer in [0, 600000]');

  const cameraView = out.cameraView ?? 'broadcast';
  if (!['broadcast', 'wing', 'behind', 'aerial', 'tactical'].includes(cameraView)) {
    configError(`--record-camera must be broadcast, wing, behind, aerial or tactical (got ${cameraView})`);
  }

  const mp4Abs = path.resolve(out.mp4);
  out.mp4Abs = mp4Abs;
  out.manifestAbs = path.resolve(out.manifestPath || `${mp4Abs}.manifest.json`);
  out.traceAbs = path.resolve(out.tracePath || `${mp4Abs}.trace.jsonl`);
  out.eventAbs = path.resolve(out.eventPath || `${mp4Abs}.events.jsonl`);
  out.frameTraceAbs = path.resolve(out.frameTracePath || `${mp4Abs}.frames.jsonl`);
  out.stillsDirAbs = out.stillsDir ? path.resolve(out.stillsDir) : null;
  out.distAbs = path.resolve(out.distDir || path.join(AUSSIE_DIR, 'dist'));
  out.ffmpegBin = out.ffmpegBin || process.env.FFMPEG || 'ffmpeg';
  out.width = width; out.height = height; out.fps = fps; out.seed = seed;
  out.targetTicks = targetTicks; out.maxTicks = maxTicks; out.maxWallSeconds = maxWallSeconds;
  out.wallDelayMs = wallDelayMs; out.minFreeMb = minFreeMb; out.cameraView = cameraView;
  out.ticksPerFrame = 60 / fps;
  out.argv = [...process.argv];
  return out;
}

function findInPath(names) {
  for (const n of names) {
    for (const dir of (process.env.PATH || '').split(path.delimiter)) {
      if (!dir) continue;
      const p = path.join(dir, n);
      try { fs.accessSync(p, fs.constants.X_OK); if (fs.statSync(p).isFile()) return p; } catch { /* keep looking */ }
    }
  }
  return null;
}

function detectChrome() {
  if (process.env.CHROME_PATH && process.env.CHROME_PATH.trim()) return process.env.CHROME_PATH;
  const onPath = findInPath(['chromium', 'chromium-browser', 'google-chrome', 'google-chrome-stable', 'chrome']);
  if (onPath) return onPath;
  for (const p of ['/usr/bin/chromium', '/usr/bin/chromium-browser', '/opt/google/chrome/chrome']) {
    if (fs.existsSync(p)) return p;
  }
  const home = process.env.HOME || os.homedir();
  for (const base of [path.join(home, '.cache', 'ms-playwright'), process.env.PLAYWRIGHT_BROWSERS_PATH].filter(Boolean)) {
    if (!fs.existsSync(base)) continue;
    for (const entry of fs.readdirSync(base).sort()) {
      if (!entry.startsWith('chromium-')) continue;
      for (const sub of ['chrome-linux/chrome', 'chrome-linux64/chrome', 'chrome-mac/Chromium.app/Contents/MacOS/Chromium']) {
        const cand = path.join(base, entry, sub);
        if (fs.existsSync(cand)) return cand;
      }
    }
  }
  return null;
}

function isHex64(s) {
  return typeof s === 'string' && /^[0-9a-f]{64}$/.test(s);
}

function sha256Buffer(buf) {
  return crypto.createHash('sha256').update(buf).digest('hex');
}
function sha256File(p) {
  return sha256Buffer(fs.readFileSync(p));
}

function gitOut(args, cwd) {
  const r = spawnSync('git', args, { cwd, encoding: 'utf8', maxBuffer: 16 * 1024 * 1024 });
  return r && r.status === 0 ? (r.stdout || '').trim() : null;
}

function assetHashesMap() {
  const pubDir = path.join(AUSSIE_DIR, 'public', 'assets');
  const trackedOut = gitOut(['ls-files', '-z', '--', 'public/assets'], AUSSIE_DIR);
  let rels = [];
  if (trackedOut !== null) {
    rels = trackedOut.split('\0').map(s => s.trim()).filter(s => s.startsWith('public/assets/') && s.length > 'public/assets/'.length);
  }
  if (rels.length === 0 && fs.existsSync(pubDir)) {
    const walk = (d) => {
      const acc = [];
      for (const ent of fs.readdirSync(d, { withFileTypes: true })) {
        const full = path.join(d, ent.name);
        if (ent.isDirectory()) acc.push(...walk(full));
        else if (ent.isFile()) acc.push(path.relative(AUSSIE_DIR, full).split(path.sep).join('/'));
      }
      return acc;
    };
    rels = walk(pubDir);
  }
  const out = {};
  for (const rel of rels.sort()) {
    const fp = path.join(AUSSIE_DIR, rel);
    if (fs.existsSync(fp) && fs.statSync(fp).isFile()) out[`aussies_rules_3d/${rel}`] = sha256File(fp);
  }
  return out;
}

function startStaticServer(rootDir) {
  const mime = {
    '.html': 'text/html; charset=utf-8', '.js': 'text/javascript; charset=utf-8', '.mjs': 'text/javascript; charset=utf-8',
    '.css': 'text/css; charset=utf-8', '.json': 'application/json; charset=utf-8', '.glb': 'model/gltf-binary',
    '.amlm': 'application/octet-stream', '.png': 'image/png', '.jpg': 'image/jpeg', '.jpeg': 'image/jpeg',
    '.webp': 'image/webp', '.svg': 'image/svg+xml', '.ico': 'image/x-icon', '.woff': 'font/woff', '.woff2': 'font/woff2',
    '.wasm': 'application/wasm', '.webmanifest': 'application/manifest+json',
  };
  return new Promise((resolve, reject) => {
    const server = http.createServer((req, res) => {
      try {
        const urlObj = new URL(req.url || '/', 'http://127.0.0.1');
        let rel = decodeURIComponent(urlObj.pathname);
        if (rel === '/' || rel === '') rel = '/index.html';
        const abs = path.resolve(rootDir, '.' + rel);
        if (!abs.startsWith(rootDir + path.sep) && abs !== rootDir) {
          res.writeHead(403); res.end('forbidden'); return;
        }
        if (!fs.existsSync(abs) || !fs.statSync(abs).isFile()) {
          res.writeHead(404); res.end('not found'); return;
        }
        const ext = path.extname(abs).toLowerCase();
        res.writeHead(200, {
          'Content-Type': mime[ext] || 'application/octet-stream',
          'Cache-Control': 'no-store',
        });
        fs.createReadStream(abs).pipe(res);
      } catch {
        try { res.writeHead(500); res.end('server error'); } catch { /* ignore */ }
      }
    });
    server.once('error', reject);
    server.listen(0, '127.0.0.1', () => {
      const addr = server.address();
      resolve({ server, port: addr.port });
    });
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
    ws.addEventListener('error', (e) => reject(new Error(`WebSocket error connecting to Chrome CDP: ${e?.message || 'error'}`)), { once: true });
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

function sleep(ms) {
  return new Promise(r => setTimeout(r, ms));
}

function startEncoder(ffmpegBin, mp4Abs, fps) {
  return new Promise((resolve) => {
    const args = [
      '-y', '-hide_banner', '-loglevel', 'error',
      '-f', 'image2pipe', '-c:v', 'png', '-framerate', String(fps), '-i', '-',
      '-an', '-c:v', 'libx264', '-preset', 'veryfast', '-crf', '20',
      '-pix_fmt', 'yuv420p', '-movflags', '+faststart', mp4Abs,
    ];
    let ff;
    try {
      ff = spawn(ffmpegBin, args, { stdio: ['pipe', 'ignore', 'pipe'] });
    } catch (e) {
      resolve({ ok: false, error: `could not spawn ffmpeg '${ffmpegBin}': ${e.message || e}` });
      return;
    }
    let errText = '';
    let closed = false;
    let exitCode = null;
    let closeCb = null;
    ff.stderr.on('data', c => { errText = (errText + c.toString('utf8')).slice(-16384); });
    ff.stdin.on('error', (err) => { errText = (errText + ` stdin-error: ${err.message || err}`).slice(-16384); });
    ff.on('error', (err) => { errText = (errText + ` spawn error: ${err.message || err}`).slice(-16384); });
    ff.on('close', (code) => { closed = true; exitCode = code; if (closeCb) closeCb(code); });
    resolve({
      ok: true, args,
      getExit: () => ({ closed, exitCode }),
      getErr: () => errText.trim(),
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
        setTimeout(() => {
          if (!closed) { try { ff.kill('SIGKILL'); } catch { /* ignore */ } }
        }, 120000).unref();
      }),
    });
  });
}

/** Decode MP4 to raw rgb24 frame-by-frame in O(frame) memory; count exact consecutive duplicates. */
function decodeVerifyMp4(ffmpegBin, mp4Abs, w, h) {
  return new Promise((resolve) => {
    let proc;
    try {
      proc = spawn(ffmpegBin, ['-v', 'error', '-i', mp4Abs, '-f', 'rawvideo', '-pix_fmt', 'rgb24', '-'], {
        stdio: ['ignore', 'pipe', 'pipe'],
      });
    } catch (e) {
      resolve({ ok: false, decodedFrames: 0, uniqueFrames: 0, duplicateFrames: 0, reason: `failed to spawn decode ffmpeg: ${e.message || e}` });
      return;
    }
    const frameBytes = w * h * 3;
    const frameBuf = Buffer.allocUnsafe(frameBytes);
    let offset = 0, decoded = 0, uniq = 0, dups = 0, partialBytes = 0;
    let prev = null;
    let errText = '';
    let settled = false;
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
      } else if (partialBytes !== 0) {
        finishOnce(false, `ffmpeg decode ended mid-frame (${partialBytes} trailing bytes)`);
      } else {
        finishOnce(true, '');
      }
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
  return { fps, duration, width: pw, height: ph, pixFmt, stderr: out.slice(-1000) };
}

function buildContactSheet(ffmpegBin, mp4Abs, capturedFrames, srcW, srcH) {
  const csPath = `${mp4Abs}.contact.jpg`;
  const stepN = capturedFrames > 12 ? Math.ceil(capturedFrames / 12) : 1;
  const cw = 320;
  const ch = Math.max(32, Math.round((320 * srcH) / Math.max(1, srcW)) & ~1);
  const vf = `select='not(mod(n\\,${stepN}))',scale=${cw}:${ch}:force_original_aspect_ratio=decrease,pad=${cw}:${ch}:(ow-iw)/2:(oh-ih)/2:color=black,tile=4x3:padding=4:margin=4:color=black`;
  const r = spawnSync(ffmpegBin, [
    '-y', '-v', 'error', '-i', mp4Abs, '-vf', vf, '-fps_mode', 'passthrough',
    '-frames:v', '1', '-update', '1', csPath,
  ], { encoding: 'utf8', timeout: 120000 });
  if (r && r.status === 0 && fs.existsSync(csPath) && fs.statSync(csPath).size > 0) {
    return { ok: true, path: csPath, sha256: sha256File(csPath) };
  }
  return { ok: false, reason: `contact sheet generation failed (rc=${r ? r.status : 'err'}): ${((r && r.stderr) || '').replace(/\s+/g, ' ').slice(0, 200)}` };
}

function extractTimestampedStills(ffmpegBin, mp4Abs, dirAbs, simSeconds) {
  try { fs.mkdirSync(dirAbs, { recursive: true }); } catch (e) { return { ok: false, reason: `could not create stills dir: ${e.message}`, stills: [] }; }
  const stills = [];
  const problems = [];
  const ns = 8;
  for (let k = 0; k < ns; k++) {
    const tSec = (k * simSeconds) / ns;
    const ss = tSec.toFixed(2);
    const fp = path.join(dirAbs, `still_${String(k).padStart(2, '0')}_t${ss}s.png`);
    const r = spawnSync(ffmpegBin, ['-y', '-v', 'error', '-ss', ss, '-i', mp4Abs, '-frames:v', '1', fp], {
      encoding: 'utf8', timeout: 60000,
    });
    if (r && r.status === 0 && fs.existsSync(fp) && fs.statSync(fp).size > 0) {
      stills.push({ kind: 'frames', path: fp, sha256: sha256File(fp) });
    } else {
      problems.push(`timestamped still at ${ss}s failed (rc=${r ? r.status : 'err'})`);
    }
  }
  return { ok: stills.length === ns, stills, problems };
}

async function main() {
  const cfg = parseArgs(process.argv.slice(2)); // config errors exit 2 here BEFORE any mkdir or file write.
  const missing = [];
  let simTicks = 0;
  const requestedSimTicks = cfg.targetTicks;
  const expectedEncodedFrames = Math.ceil(cfg.targetTicks / cfg.ticksPerFrame);
  let capturedFrames = 0;
  let simTraceSha256 = '', eventTraceSha256 = '';
  let simTraceText = '', eventTraceText = '', frameTraceText = '';
  let matchClockRunningSeconds = 0, quarter = 1, clockSecondsRemaining = 0;
  let firstLiveTick = -1, meanOnFieldPlayers = 0, finalScoreSummary = null, finalPhase = '', teamsNames = ['Home', 'Away'], quarterSecondsSetting = 1200;
  let rendererStr = 'unknown (browser not reached)';
  let mode = 'software';
  let measuredFps = 0, videoDuration = 0, pixFmt = '', pixW = 0, pixH = 0;
  let decodedFrames = 0, uniqueFrames = 0, duplicateFrames = 0;
  let mp4Sha256 = '';
  let contactSheetPath = '', contactSheetSha = '';
  let stillArtifacts = [];
  let wallSeconds = 0;
  const tracePath = cfg.traceAbs, eventPath = cfg.eventAbs, frameTracePath = cfg.frameTraceAbs;

  const assetHashes = assetHashesMap();

  // Git metadata (non-fatal if absent, e.g. tarball checkout).
  let repoSha = gitOut(['rev-parse', 'HEAD'], REPO_ROOT) || '';
  let dirtyWorktree = false, dirtyWorktreeKnown = false;
  if (/^[0-9a-f]{40}$/.test(repoSha)) {
    const st = gitOut(['status', '--porcelain', '--untracked-files=no'], REPO_ROOT);
    if (st !== null) { dirtyWorktree = st.length > 0; dirtyWorktreeKnown = true; }
  } else {
    repoSha = sha256Buffer(Buffer.from(Object.values(assetHashes).join('|') || 'aussie-match-recorder')).slice(0, 40);
  }

  let ws = null, chrome = null, server = null, encoder = null, userDataDir = '';

  try {
    // Create output directories ONLY AFTER all config validation has passed.
    for (const f of [cfg.mp4Abs, cfg.manifestAbs, tracePath, eventPath, frameTracePath]) {
      fs.mkdirSync(path.dirname(f), { recursive: true });
    }

    if (!fs.existsSync(path.join(cfg.distAbs, 'index.html'))) {
      throw new Error(`built Aussie dist/index.html not found at ${path.join(cfg.distAbs, 'index.html')} — run 'cd aussies_rules_3d && npm run build' first (or pass --dist DIR)`);
    }
    const chromeBin = cfg.chromeBin || detectChrome();
    if (!chromeBin) throw new Error('Chrome/Chromium binary not found (pass --chrome BIN or set CHROME_PATH)');
    if (!path.isAbsolute(chromeBin) && !findInPath([chromeBin])) {
      throw new Error(`Chrome binary '${chromeBin}' was not found on PATH (pass an absolute path via --chrome)`);
    }
    if (path.isAbsolute(cfg.ffmpegBin) && !fs.existsSync(cfg.ffmpegBin)) {
      throw new Error(`ffmpeg binary not found at ${cfg.ffmpegBin} (pass --ffmpeg BIN or set FFMPEG)`);
    }

    userDataDir = fs.mkdtempSync(path.join(os.tmpdir(), 'afl-rec-chrome-'));
    const srv = await startStaticServer(cfg.distAbs);
    server = srv.server;
    const postQ = cfg.post === 'off' ? '&post=0' : '';
    const pageUrl = `http://127.0.0.1:${srv.port}/?ab=1&drive=manual&recordMatch=1&lod=${encodeURIComponent(cfg.lod)}${postQ}`;

    encoder = await startEncoder(cfg.ffmpegBin, cfg.mp4Abs, cfg.fps);
    if (!encoder.ok) throw new Error(encoder.error);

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
    } finally {
      fs.closeSync(outFd); fs.closeSync(errFd);
    }
    chrome.on('error', (e) => { chrome._spawnErr = String(e.message || e); });

    let chromePort = null;
    const tChrome0 = Date.now();
    while (Date.now() - tChrome0 < 90000) {
      if (chrome._spawnErr) throw new Error(`Chrome failed to launch (${chromeBin}): ${chrome._spawnErr}`);
      if (chrome.exitCode !== null) {
        const cerr = fs.existsSync(path.join(userDataDir, 'chrome.err')) ? fs.readFileSync(path.join(userDataDir, 'chrome.err'), 'utf8').slice(-600) : '';
        throw new Error(`Chrome exited with code ${chrome.exitCode} before DevTools became ready${cerr ? ': ' + cerr.replace(/\s+/g, ' ') : ''}`);
      }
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
    if (!pageWsUrl) throw new Error('Could not get a page target webSocketDebuggerUrl from Chrome');

    const cdp = createCdp(pageWsUrl);
    ws = cdp;
    await cdp.open();
    await cdp.send('Page.enable');
    const overrideMetrics = () => cdp.send('Emulation.setDeviceMetricsOverride', {
      width: cfg.width, height: cfg.height, deviceScaleFactor: 1, mobile: false,
    });
    await overrideMetrics();
    await cdp.send('Page.navigate', { url: pageUrl });

    const tNav0 = Date.now();
    let ready = false;
    while (Date.now() - tNav0 < 120000) {
      if (chrome.exitCode !== null) throw new Error(`Chrome exited during page load (code ${chrome.exitCode})`);
      try {
        ready = await cdp.evaluate('window.__captureReady === true && typeof window.__matchRecording?.setup === "function"');
      } catch { /* execution context swapping during navigation: keep polling */ }
      if (ready) break;
      await sleep(250);
    }
    if (!ready) throw new Error('window.__captureReady and __matchRecording.setup did not become ready within 120s');

    await overrideMetrics();
    const setupRes = await cdp.evaluate(`window.__matchRecording.setup(${JSON.stringify({
      seed: cfg.seed, fps: cfg.fps, width: cfg.width, height: cfg.height,
      targetTicks: cfg.targetTicks, cameraView: cfg.cameraView,
      maxTicks: cfg.maxTicks, maxWallSeconds: cfg.maxWallSeconds,
    })})`);
    if (!setupRes || setupRes.ok !== true) {
      throw new Error(`__matchRecording.setup rejected config: ${JSON.stringify(setupRes?.errors || setupRes)}`);
    }
    rendererStr = String(setupRes.renderer || rendererStr);
    mode = setupRes.mode === 'gpu' ? 'gpu' : 'software';
    if (typeof setupRes.quarterSecondsSetting === 'number') quarterSecondsSetting = setupRes.quarterSecondsSetting;
    if (Array.isArray(setupRes.teams) && setupRes.teams.length === 2) teamsNames = setupRes.teams;

    const raf2 = 'new Promise(r => requestAnimationFrame(() => requestAnimationFrame(() => r(true))))';
    const tWall0 = performance.now();
    while (simTicks < cfg.targetTicks) {
      const wallElapsedS = (performance.now() - tWall0) / 1000;
      if (wallElapsedS > cfg.maxWallSeconds) {
        missing.push(`wall-clock safety ceiling reached (${wallElapsedS.toFixed(2)}s > ${cfg.maxWallSeconds}s)`);
        break;
      }
      if (cfg.minFreeMb > 0) {
        try {
          const st = fs.statfsSync(path.dirname(cfg.mp4Abs));
          const freeMb = (Number(st.bavail) * Number(st.bsize)) / (1024 * 1024);
          if (freeMb < cfg.minFreeMb) {
            missing.push(`disk-space floor reached (${freeMb.toFixed(1)} MB free < ${cfg.minFreeMb} MB minimum)`);
            break;
          }
        } catch { /* statfs unsupported on this FS: rely on write errors */ }
      }

      const step = await cdp.evaluate('window.__matchRecording.advanceFrame()');
      if (!step || step.ok !== true) throw new Error(`advanceFrame failed: ${JSON.stringify(step)}`);
      simTicks = step.simTicks;

      await cdp.evaluate(raf2, true);
      const shot = await cdp.send('Page.captureScreenshot', { format: 'png' });
      if (!shot || !shot.data) throw new Error('Page.captureScreenshot returned no PNG data');
      const png = Buffer.from(shot.data, 'base64');
      if (png.length < 24 || png.readUInt32BE(0) !== 0x89504e47) throw new Error('captured frame is not a valid PNG');
      const pw = png.readUInt32BE(16), ph = png.readUInt32BE(20);
      if (pw !== cfg.width || ph !== cfg.height) {
        throw new Error(`captured PNG dimensions ${pw}x${ph} do not match requested ${cfg.width}x${cfg.height}`);
      }
      const wErr = await encoder.write(png);
      if (wErr) throw wErr;
      capturedFrames++;
      if (cfg.wallDelayMs > 0) await sleep(cfg.wallDelayMs);
    }
    wallSeconds = (performance.now() - tWall0) / 1000;

    const fin = await cdp.evaluate('window.__matchRecording.finish()');
    if (!fin || fin.ok !== true) throw new Error(`__matchRecording.finish failed: ${JSON.stringify(fin)}`);
    simTicks = fin.simTicks;
    simTraceSha256 = fin.simTraceSha256;
    eventTraceSha256 = fin.eventTraceSha256;
    simTraceText = fin.simTraceText;
    eventTraceText = fin.eventTraceText;
    frameTraceText = fin.frameTraceText;
    matchClockRunningSeconds = fin.matchClockRunningSeconds;
    quarter = fin.quarter; clockSecondsRemaining = fin.clockSecondsRemaining;
    firstLiveTick = fin.firstLiveTick ?? -1;
    meanOnFieldPlayers = Number(fin.meanOnFieldPlayers || 0);
    finalPhase = String(fin.phase || '');
    if (fin.phaseScoreHome && fin.phaseScoreAway) {
      finalScoreSummary = { home: fin.phaseScoreHome, away: fin.phaseScoreAway };
    }
    if (Array.isArray(fin.teams) && fin.teams.length === 2) teamsNames = fin.teams;
    rendererStr = fin.renderer || rendererStr;
    mode = fin.mode === 'gpu' ? fin.mode : 'software';
  } catch (err) {
    missing.push(`recording runtime failure after ${simTicks}/${requestedSimTicks} sim ticks (${capturedFrames} frames captured): ${String(err?.message || err).slice(0, 380)}`);
  } finally {
    if (ws) ws.close();
    if (chrome && chrome.pid) {
      try { process.kill(-chrome.pid, 'SIGKILL'); } catch { try { chrome.kill('SIGKILL'); } catch { /* ignore */ } }
    }
    if (server) {
      try { server.closeAllConnections?.(); } catch { /* ignore */ }
      try { server.close(); } catch { /* ignore */ }
    }
    if (userDataDir) {
      try { fs.rmSync(userDataDir, { recursive: true, force: true }); } catch { /* Chrome still cleaning: best-effort */ }
    }
  }

  // Finalize encoder (close stdin so moov atom is written into partial or full MP4).
  let ffExit = encoder && encoder.ok ? 0 : -1;
  let ffStderr = '';
  if (encoder && encoder.ok) {
    const finRes = await encoder.finish();
    ffExit = finRes.exitCode === null ? -1 : finRes.exitCode;
    ffStderr = String(finRes.stderr || '');
  }
  if (ffExit !== 0) {
    const snip = ffStderr.replace(/\s+/g, ' ').trim().slice(0, 200);
    missing.push(`ffmpeg encoder exited with status ${ffExit}${snip ? ': ' + snip : ''}`);
  }
  if (simTicks < requestedSimTicks) {
    missing.push(`only ${simTicks} of ${requestedSimTicks} requested sim ticks were recorded`);
  }
  if (capturedFrames === 0) missing.push('0 rendered frames were captured before failure');

  // Write sidecar traces and hash exact bytes on disk.
  try {
    fs.writeFileSync(tracePath, simTraceText);
    fs.writeFileSync(eventPath, eventTraceText);
    fs.writeFileSync(frameTracePath, frameTraceText);
    const tsDisk = sha256File(tracePath);
    const evDisk = sha256File(eventPath);
    if (simTraceSha256 && simTraceSha256 !== tsDisk) missing.push('sim trace sidecar sha256 does not match browser hash');
    if (eventTraceSha256 && eventTraceSha256 !== evDisk) missing.push('event trace sidecar sha256 does not match browser hash');
    simTraceSha256 = tsDisk;
    eventTraceSha256 = evDisk;
  } catch (e) {
    missing.push(`failed to write trace sidecars: ${String(e.message || e)}`);
  }

  // Inspect & decode-verify MP4 from ffmpeg itself (never assume encoder success == content).
  if (fs.existsSync(cfg.mp4Abs) && fs.statSync(cfg.mp4Abs).size > 0) {
    mp4Sha256 = sha256File(cfg.mp4Abs);
    const info = measureMp4Info(cfg.ffmpegBin, cfg.mp4Abs);
    measuredFps = info.fps; videoDuration = info.duration;
    pixFmt = info.pixFmt; pixW = info.width; pixH = info.height;
    if (capturedFrames > 0) {
      const dec = await decodeVerifyMp4(cfg.ffmpegBin, cfg.mp4Abs, cfg.width, cfg.height);
      decodedFrames = dec.decodedFrames; uniqueFrames = dec.uniqueFrames; duplicateFrames = dec.duplicateFrames;
      if (!dec.ok) missing.push(`MP4 decode-verify failed after ${decodedFrames} of ${capturedFrames} frames${dec.reason ? ': ' + dec.reason : ''}`);
      else {
        if (decodedFrames !== capturedFrames) missing.push(`MP4 decodes to ${decodedFrames} frames, expected ${capturedFrames} captured`);
        if (pixW !== cfg.width || pixH !== cfg.height) missing.push(`decoded dimensions ${pixW}x${pixH} != ${cfg.width}x${cfg.height}`);
        if (pixFmt !== 'yuv420p') missing.push(`MP4 pixel format is '${pixFmt || '(unknown)'}', expected yuv420p`);
      }
      if (capturedFrames !== expectedEncodedFrames) {
        missing.push(`captured ${capturedFrames} frames != expected ${expectedEncodedFrames}`);
      }
      if (missing.length === 0 && Math.abs(measuredFps - cfg.fps) > 0.05) {
        missing.push(`actual encoded fps ${measuredFps} differs from requested ${cfg.fps}`);
      }
    }
  } else if (missing.length === 0) {
    missing.push('MP4 output file is missing or empty');
  }

  if (Object.keys(assetHashes).length === 0) missing.push('assetHashes is empty (no tracked GLB assets hashed)');

  // Optional review outputs (never edit the MP4).
  if (cfg.contactSheet) {
    if (fs.existsSync(cfg.mp4Abs) && capturedFrames > 0) {
      const cs = buildContactSheet(cfg.ffmpegBin, cfg.mp4Abs, capturedFrames, cfg.width, cfg.height);
      if (cs.ok) { contactSheetPath = cs.path; contactSheetSha = cs.sha256; }
      else missing.push(cs.reason);
    } else {
      missing.push('requested --record-contact-sheet could not run because no MP4 frames were captured');
    }
  }
  if (cfg.stillsDirAbs) {
    if (fs.existsSync(cfg.mp4Abs) && capturedFrames > 0) {
      const st = extractTimestampedStills(cfg.ffmpegBin, cfg.mp4Abs, cfg.stillsDirAbs, simTicks / 60);
      stillArtifacts = st.stills;
      for (const p of st.problems || []) missing.push(p);
      if (!st.ok && (st.problems || []).length === 0) missing.push('requested --record-frames stills incomplete');
    } else {
      missing.push('requested --record-frames could not extract stills (0 captured frames)');
    }
  }

  const simSec = simTicks / 60;
  const uniqueCadenceFps = simSec > 0 ? uniqueFrames / simSec : 0;
  const cameraPathId = `broadcast-camera-view:${cfg.cameraView}`;
  let commandStr = '';
  try {
    commandStr = (cfg.argv || []).map(a => (/[\s"]/.test(a) ? JSON.stringify(a) : a)).join(' ');
  } catch { commandStr = 'node tools/record_match.mjs'; }

  const traceOk = isHex64(simTraceSha256) && isHex64(eventTraceSha256);
  const sidecarExists = fs.existsSync(tracePath) && fs.existsSync(eventPath);

  function buildManifest(completeFlag, exitCodeFlag, missList) {
    const artifacts = [
      { kind: 'video', path: cfg.mp4Abs, ...(mp4Sha256 ? { sha256: mp4Sha256 } : {}) },
    ];
    if (traceOk && sidecarExists) {
      artifacts.push({ kind: 'report', path: tracePath, sha256: simTraceSha256 });
      artifacts.push({ kind: 'report', path: eventPath, sha256: eventTraceSha256 });
      artifacts.push({ kind: 'report', path: frameTracePath, sha256: sha256File(frameTracePath) });
    }
    if (contactSheetPath && contactSheetSha) artifacts.push({ kind: 'frames', path: contactSheetPath, sha256: contactSheetSha });
    for (const s of stillArtifacts) artifacts.push(s);

    return {
      schemaVersion: 1,
      repoSha,
      dirtyWorktree,
      dirtyWorktreeKnown,
      sport: 'aussie-rules-3d',
      scenarioId: 'ai-vs-ai-live-match',
      cameraPathId,
      cameraPolicy: cfg.cameraView,
      mode,
      renderer: rendererStr,
      device: { name: mode === 'software' ? `software renderer (${rendererStr.slice(0, 80)})` : 'host GPU WebGL2', driver: 'WebGL2 via Chromium ANGLE' },
      seed: cfg.seed,
      aiVsAi: true,
      humanInputs: false,
      simTicks,
      requestedSimTicks,
      simulatedMatchSeconds: simSec,
      requestedSimSeconds: requestedSimTicks / 60,
      matchClockSeconds: matchClockRunningSeconds,
      quarter,
      clockSecondsRemaining,
      durationSeconds: simSec,
      videoDurationSeconds: videoDuration,
      wallClockSeconds: Number(wallSeconds.toFixed(3)),
      width: cfg.width,
      height: cfg.height,
      requestedFps: cfg.fps,
      actualEncodedFps: measuredFps,
      ticksPerFrame: cfg.ticksPerFrame,
      simHz: 60,
      clockSpeedMultiplier: 1,
      expectedEncodedFrames,
      capturedFrames,
      decodedFrames,
      uniqueFrames,
      duplicateFrames,
      uniqueCadenceFps,
      uniqueFrameMethod: UNIQUE_METHOD,
      pixelFormat: pixFmt || 'yuv420p',
      simTraceSha256,
      eventTraceSha256,
      tracePath,
      eventTracePath: eventPath,
      frameTracePath,
      traceHashMethod: 'simTraceSha256=sha256(.trace.jsonl UTF-8 bytes, 1 JSON line per 60Hz sim tick after MatchSim.update); eventTraceSha256=sha256(.events.jsonl UTF-8 bytes, per-tick MatchEvent[] returned by MatchSim.update); both independent of capture fps and wall time',
      traceHashScopeNote: 'Trace folds full on-field + bench player positions/velocities, ball position/velocity/mode/holder, quarter/clock/scores/phase per sim tick; events fold the return value of sim.update() (not state.events).',
      preparationIncluded: false,
      matchStartFrame: 0,
      matchStartTick: 0,
      continuousUnedited: true,
      replaysIncluded: false,
      complete: completeFlag,
      exitCode: exitCodeFlag,
      humanReview: 'pending',
      humanReviewApproved: false,
      buildFlags: 'vite production dist build; browser WebGL2 rendered by Chromium ANGLE (see renderer); LOD=' + cfg.lod + ', post=' + cfg.post,
      lod: cfg.lod,
      post: cfg.post,
      teams: teamsNames,
      firstLiveTick,
      meanOnFieldPlayers: Number(meanOnFieldPlayers.toFixed(4)),
      finalPhase,
      finalScore: finalScoreSummary,
      quarterSecondsSetting,
      command: commandStr,
      argv: cfg.argv,
      captureToolVersion: TOOL_VERSION,
      assetHashes,
      artifacts,
      contactSheetPath,
      missing: [...missList],
    };
  }

  let manifest = buildManifest(missing.length === 0, missing.length === 0 ? 0 : 1, missing);
  const schema = loadCaptureSchema();
  let vr = validateCaptureManifest(manifest, { schema, requireComplete: manifest.complete });
  if (!vr.ok) {
    for (const e of vr.errors) missing.push(`manifest validation: ${e}`);
    manifest = buildManifest(false, 1, missing);
    vr = validateCaptureManifest(manifest, { schema, requireComplete: false });
  }

  fs.mkdirSync(path.dirname(cfg.manifestAbs), { recursive: true });
  fs.writeFileSync(cfg.manifestAbs, JSON.stringify(manifest, null, 2) + '\n');

  process.stdout.write(
    `MATCH_RECORDING_RESULT: complete=${manifest.complete} simTicks=${simTicks}/${requestedSimTicks} ` +
    `frames=${capturedFrames} decoded=${decodedFrames} unique=${uniqueFrames} dup=${duplicateFrames} ` +
    `encFps=${measuredFps} uniqueFps=${uniqueCadenceFps.toFixed(3)} simTraceSha256=${simTraceSha256.slice(0, 16)}... ` +
    `mp4=${cfg.mp4Abs} manifest=${cfg.manifestAbs}\n`
  );
  return manifest.exitCode;
}

main().then(code => {
  process.exit(code);
}).catch(err => {
  process.stderr.write(`match recorder unexpected fatal error: ${String(err?.stack || err)}\n`);
  process.exit(1);
});
