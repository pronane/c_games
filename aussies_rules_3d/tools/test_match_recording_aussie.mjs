#!/usr/bin/env node
/**
 * End-to-end contract tests for Aussie Rules 3D's deterministic AI-vs-AI match
 * recorder (`tools/record_match.mjs`) against real Chromium + SwiftShader renders.
 * Mirrors `tools/test_match_recording_c.py` for Gaelic Football 3D and Hurling 3D (#1030).
 *
 * Serial execution (ONE Chrome at a time — never parallel on software renderers).
 * Zero npm dependencies beyond Node >= 22, plus Chrome/Chromium and ffmpeg (libx264).
 *
 * Checks:
 *  1. Config errors -> exit code 2, `RECORD_MATCH_CONFIG_ERROR` on stderr, ZERO files
 *     and ZERO directories created (checked inside fresh per-case working directories).
 *  2. Runtime wall-clock safety ceiling -> exit code 1, partial MP4/manifest written,
 *     manifest has `complete:false`, non-empty specific `missing[]`,
 *     `humanReview:"pending"`, `humanReviewApproved:false`, `continuousUnedited:true`,
 *     passes schema/truthfulness validator WITHOUT `--complete` and fails WITH it.
 *  3. Full short captures (`complete:true` via validator `--complete`):
 *     Run A (fps=10) vs Run B (fps=5 + extra wall delay) vs Run C (cameraView='wing'):
 *       - Same seed + sim duration reproduce byte-identical `simTraceSha256` and
 *         `eventTraceSha256` across capture fps, injected wall delay AND camera view.
 *       - `simTicks == requestedSimTicks`, simulated duration == requested duration,
 *         encoded FPS == requested fps, `uniqueFrames == decodedFrames == capturedFrames`
 *         (`expectedEncodedFrames`), NO duplicate frames, pixelFormat `yuv420p`.
 *       - `simTraceSha256`/`eventTraceSha256` match sha256 of `.trace.jsonl`/`.events.jsonl`
 *         files on disk, and `.trace.jsonl` has exactly `simTicks` lines (1 per 60Hz tick).
 *       - Manifest `assetHashes` is non-empty with 64-hex hashes; `mode == 'software'` on SwiftShader.
 *       - Decoding MP4 frame 0 vs final frame proves the 3D scene actually moves (no frozen video!).
 *       - Run C with a different camera policy produces different pixels (`videoSha256` differs).
 *       - Run A optional contact sheet (valid JPEG) + 8 timestamped PNG stills exist.
 *
 * Usage:
 *   node tools/record_match.mjs # (recorder itself)
 *   node tools/test_match_recording_aussie.mjs [--dist DIR] [--chrome BIN] [--ffmpeg BIN] [--seconds 3]
 *                                                          [--artifact-dir DIR]
 *   Pass --artifact-dir DIR to write all runs (complete MP4s, partial ceiling MP4, manifests, traces,
 *   contact sheet and stills) into DIR and keep them (used by CI to upload smoke artifacts).
 */
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import crypto from 'node:crypto';
import { spawn, spawnSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';

const HERE = path.dirname(fileURLToPath(import.meta.url));
const AUSSIE_DIR = path.resolve(HERE, '..');
const REPO_ROOT = path.resolve(AUSSIE_DIR, '..');
const DRIVER = path.join(HERE, 'record_match.mjs');
const VALIDATOR = path.join(REPO_ROOT, 'shared', 'acceptance', 'validate_capture_manifest.mjs');

function parseCli(argv) {
  const out = { seconds: 3, artifactDir: null };
  for (let i = 0; i < argv.length; i++) {
    const a = argv[i];
    const next = argv[i + 1];
    if (a === '--dist') { out.dist = next; i++; }
    else if (a === '--chrome') { out.chrome = next; i++; }
    else if (a === '--ffmpeg') { out.ffmpeg = next; i++; }
    else if (a === '--seconds') { out.seconds = Number(next); i++; }
    else if (a === '--keep') { out.keep = true; }
    else if (a === '--artifact-dir') { out.artifactDir = path.resolve(next); i++; }
    else throw new Error(`Unknown test argument ${a}`);
  }
  if (!Number.isFinite(out.seconds) || out.seconds < 1) throw new Error('--seconds must be >= 1');
  return out;
}

function sha256File(p) {
  return crypto.createHash('sha256').update(fs.readFileSync(p)).digest('hex');
}
function assert(cond, msg) {
  if (!cond) throw new Error(`ASSERTION FAILED: ${msg}`);
}

function runValidator(manifestPath, requireComplete) {
  const args = [VALIDATOR];
  if (requireComplete) args.push('--complete');
  args.push(manifestPath);
  const r = spawnSync(process.execPath, args, { encoding: 'utf8', timeout: 30000 });
  return { ok: r.status === 0, out: `${r.stdout || ''}${r.stderr || ''}`.trim() };
}

function runDriverAsync(args, timeoutMs) {
  return new Promise((resolve) => {
    // detached:true puts the driver and its Chrome child in their own process group so a timeout can kill the whole group.
    const p = spawn(process.execPath, [DRIVER, ...args], { cwd: AUSSIE_DIR, detached: true, stdio: ['ignore', 'pipe', 'pipe'] });
    let out = '', err = '';
    let done = false;
    const timer = setTimeout(() => {
      if (done) return;
      try { process.kill(-p.pid, 'SIGKILL'); } catch { try { p.kill('SIGKILL'); } catch { /* ignore */ } }
      err += `\n[test harness] driver timed out after ${timeoutMs} ms\n`;
    }, timeoutMs);
    p.stdout.on('data', c => { const s = c.toString('utf8'); out += s; process.stdout.write(s); });
    p.stderr.on('data', c => { const s = c.toString('utf8'); err += s; process.stderr.write(s); });
    p.on('error', (e) => {
      if (done) return; done = true; clearTimeout(timer);
      err += `\nspawn error: ${e.message || e}\n`;
      resolve({ status: -1, stdout: out, stderr: err });
    });
    p.on('close', (code) => {
      if (done) return; done = true; clearTimeout(timer);
      resolve({ status: code, stdout: out, stderr: err });
    });
  });
}

/** Compare frame 0 vs final decoded MP4 pixels to prove the rendered 3D scene really moves. */
function measureSceneMotion(ffmpegBin, mp4Abs, width, height, simSeconds) {
  const grab = (ss) => {
    const r = spawnSync(ffmpegBin, ['-v', 'error', '-ss', String(ss), '-i', mp4Abs, '-frames:v', '1', '-f', 'rawvideo', '-pix_fmt', 'rgb24', '-'], {
      maxBuffer: 64 * 1024 * 1024, timeout: 60000,
    });
    return r.status === 0 ? r.stdout : Buffer.alloc(0);
  };
  const a = grab(0);
  const b = grab(Math.max(0.2, simSeconds - 0.5).toFixed(2));
  const frameBytes = width * height * 3;
  if (a.length < frameBytes || b.length < frameBytes) return { ok: false, changedFraction: 0 };
  let changed = 0, sampled = 0;
  // Sample across the whole frame (players/camera move across field).
  for (let j = 0; j < frameBytes; j += 12) {
    sampled++;
    if (Math.abs(a[j] - b[j]) + Math.abs(a[j + 1] - b[j + 1]) + Math.abs(a[j + 2] - b[j + 2]) > 45) changed++;
  }
  const changedFraction = sampled > 0 ? changed / sampled : 0;
  return { ok: changedFraction > 0.01, changedFraction };
}

async function main() {
  const opt = parseCli(process.argv.slice(2));
  const work = opt.artifactDir || fs.mkdtempSync(path.join(os.tmpdir(), 'afl_rec_test_'));
  fs.mkdirSync(work, { recursive: true });
  const log = (msg) => console.log(`\n[match-recording-aussie] ${msg}`);
  const driverArgsCommon = [];
  if (opt.dist) driverArgsCommon.push('--dist', opt.dist);
  if (opt.ffmpeg) driverArgsCommon.push('--ffmpeg', opt.ffmpeg);
  if (opt.chrome) driverArgsCommon.push('--chrome', opt.chrome);
  const timeoutPerRun = Math.max(600000, opt.seconds * 90000); // generous SwiftShader budget

  log(`Work directory: ${work}`);
  const failures = [];
  const results = {};

  const runGroup = async (name, fn) => {
    log(`START ${name}`);
    const t0 = Date.now();
    try {
      const detail = await fn();
      results[name] = detail || true;
      log(`PASS  ${name} (${((Date.now() - t0) / 1000).toFixed(1)}s)`);
    } catch (e) {
      failures.push(`${name}: ${e?.message || e}`);
      log(`FAIL  ${name} (${((Date.now() - t0) / 1000).toFixed(1)}s): ${e?.message || e}`);
    }
  };

  await runGroup('config-errors-exit2-zero-files', async () => {
    const cfgCases = [
      ['missing --record-match', []],
      ['fps 17 does not divide 60', ['--record-fps', '17']],
      ['fps 0', ['--record-fps', '0']],
      ['odd width 641', ['--record-width', '641']],
      ['odd height 481', ['--record-height', '481']],
      ['seconds XOR ticks', ['--record-seconds', '2', '--record-ticks', '120']],
      ['negative ticks', ['--record-ticks', '-5']],
      ['negative seed', ['--seed', '-1']],
      ['exceeds max-ticks safety ceiling', ['--record-ticks', '1200', '--record-max-ticks', '600']],
      ['unknown camera policy', ['--record-camera', 'helicopter']],
      ['zero seconds', ['--record-seconds', '0']],
      ['unknown flag', ['--definitely-not-a-flag']],
    ];
    cfgCases.forEach(([label, extra], idx) => {
      const wd = fs.mkdtempSync(path.join(work, `cfg_${idx}_`));
      const mp4 = path.join(wd, 'nested', 'out.mp4');
      const cleanArgs = [DRIVER, ...extra];
      if (label !== 'missing --record-match') cleanArgs.push('--record-match', mp4);
      const r = spawnSync(process.execPath, cleanArgs, { cwd: wd, encoding: 'utf8', timeout: 30000 });
      assert(r.status === 2, `${label}: expected exit 2, got ${r.status} (stderr: ${r.stderr})`);
      assert((r.stderr || '').includes('RECORD_MATCH_CONFIG_ERROR'), `${label}: stderr lacks RECORD_MATCH_CONFIG_ERROR: ${r.stderr}`);
      assert(fs.readdirSync(wd).length === 0, `${label}: expected 0 files/dirs created in ${wd}, found ${fs.readdirSync(wd)}`);
    });
    return { cases: cfgCases.length };
  });

  await runGroup('wall-ceiling-partial-manifest-exit1', async () => {
    const mp4 = path.join(work, 'ceiling', 'ceil.mp4');
    const args = [...driverArgsCommon, '--record-match', mp4, '--record-seconds', '3', '--record-fps', '5',
      '--record-width', '480', '--record-height', '270', '--record-max-wall-seconds', '0.05'];
    const r = await runDriverAsync(args, timeoutPerRun);
    assert(r.status === 1, `expected exit 1 on wall ceiling, got ${r.status}\n${r.stdout}\n${r.stderr}`);
    const mfPath = `${mp4}.manifest.json`;
    assert(fs.existsSync(mfPath), 'partial manifest missing');
    const m = JSON.parse(fs.readFileSync(mfPath, 'utf8'));
    assert(m.complete === false, 'partial manifest must have complete:false');
    assert(Array.isArray(m.missing) && m.missing.length > 0, 'partial manifest missing[] must be non-empty');
    assert(m.missing.some(s => s.toLowerCase().includes('wall-clock safety ceiling')), `missing[] lacks specific wall-ceiling reason: ${JSON.stringify(m.missing)}`);
    assert(m.humanReview === 'pending' && m.humanReviewApproved === false, 'human review flags violated');
    assert(m.continuousUnedited === true, 'continuousUnedited must be true on partial captures too');
    assert(m.simTicks < m.requestedSimTicks, `simTicks (${m.simTicks}) should be truncated below requested ${m.requestedSimTicks}`);
    const vOk = runValidator(mfPath, false);
    assert(vOk.ok, `validator failed on partial manifest: ${vOk.out}`);
    const vStrict = runValidator(mfPath, true);
    assert(!vStrict.ok, 'validator --complete must reject a partial manifest');
    return { simTicks: m.simTicks, missing: m.missing };
  });

  const runRecord = async (tag, extra) => {
    const mp4 = path.join(work, tag, `${tag}.mp4`);
    const args = [
      ...driverArgsCommon, '--record-match', mp4, '--seed', '20261030',
      '--record-width', '640', '--record-height', '360', '--lod', 'performance',
      ...extra,
    ];
    const r = await runDriverAsync(args, timeoutPerRun);
    assert(r.status === 0, `run ${tag} failed rc=${r.status}\n${r.stdout}\n${r.stderr}`);
    const mfPath = `${mp4}.manifest.json`;
    assert(fs.existsSync(mfPath), `manifest missing for ${tag}`);
    const m = JSON.parse(fs.readFileSync(mfPath, 'utf8'));
    const v = runValidator(mfPath, true);
    assert(v.ok, `validator --complete failed for ${tag}: ${v.out}`);

    assert(m.sport === 'aussie-rules-3d', `sport is ${m.sport}`);
    assert(m.complete === true && m.missing.length === 0, 'complete true requires empty missing');
    assert(m.aiVsAi === true && m.humanInputs === false, 'must be AI-vs-AI with no human inputs');
    assert(m.simTicks === m.requestedSimTicks && m.simTicks > 0, `simTicks mismatch: ${m.simTicks}/${m.requestedSimTicks}`);
    assert(m.expectedEncodedFrames === m.capturedFrames && m.decodedFrames === m.capturedFrames, `frame accounting mismatch: expected ${m.expectedEncodedFrames}, captured ${m.capturedFrames}, decoded ${m.decodedFrames}`);
    assert(m.uniqueFrames === m.decodedFrames && m.duplicateFrames === 0, `duplicates detected: unique=${m.uniqueFrames} dup=${m.duplicateFrames} decoded=${m.decodedFrames}`);
    assert(Math.abs(m.simulatedMatchSeconds - m.requestedSimSeconds) < 1e-9, 'simulated duration != requested duration');
    assert(Math.abs(m.simulatedMatchSeconds - m.durationSeconds) < 1e-9, 'durationSeconds must equal simulatedMatchSeconds');
    assert(m.actualEncodedFps === m.requestedFps, `actualEncodedFps ${m.actualEncodedFps} != requestedFps ${m.requestedFps}`);
    assert(Math.abs(m.uniqueCadenceFps - m.requestedFps) < 0.01, `uniqueCadenceFps ${m.uniqueCadenceFps} != requestedFps ${m.requestedFps}`);
    assert(m.pixelFormat === 'yuv420p', `pixelFormat ${m.pixelFormat} != yuv420p`);
    assert(m.width === 640 && m.height === 360, `dimensions ${m.width}x${m.height} != 640x360`);
    assert(m.clockSpeedMultiplier === 1, 'clockSpeedMultiplier must be 1 (never speed up clock)');
    assert(m.humanReview === 'pending' && m.humanReviewApproved === false && m.continuousUnedited === true, 'truthfulness flags violated');
    assert(m.assetHashes && Object.keys(m.assetHashes).length >= 5, 'assetHashes must hash tracked assets');
    for (const [k, vh] of Object.entries(m.assetHashes)) {
      assert(/^[0-9a-f]{64}$/.test(vh), `assetHashes['${k}'] invalid hash`);
    }

    const tracePath = m.tracePath, evPath = m.eventTracePath;
    assert(fs.existsSync(tracePath) && fs.existsSync(evPath), 'sidecar trace files missing');
    assert(sha256File(tracePath) === m.simTraceSha256, 'simTraceSha256 != sha256(trace.jsonl)');
    assert(sha256File(evPath) === m.eventTraceSha256, 'eventTraceSha256 != sha256(events.jsonl)');
    const tLines = fs.readFileSync(tracePath, 'utf8').trim().split('\n').filter(Boolean);
    assert(tLines.length === m.simTicks, `trace lines (${tLines.length}) != simTicks (${m.simTicks})`);
    const t0 = JSON.parse(tLines[0]), tLast = JSON.parse(tLines[tLines.length - 1]);
    assert(t0.tick === 1 && tLast.tick === m.simTicks, 'trace ticks not contiguous from 1');
    assert(tLast.onField === 36, `expected 36 on field, got ${tLast.onField}`);

    // If recorded with `--record-max-wall-seconds`... not for A/B/C, always full requested duration.
    return m;
  };

  await runGroup('record-A-fps10-complete-and-motion', async () => {
    const stDir = path.join(work, 'stills_A');
    const m = await runRecord('runA', ['--record-seconds', String(opt.seconds), '--record-fps', '10',
      '--record-contact-sheet', '--record-frames', stDir]);
    assert(fs.existsSync(m.contactSheetPath), `contact sheet missing at ${m.contactSheetPath}`);
    const csHead = fs.readFileSync(m.contactSheetPath).subarray(0, 3);
    assert(csHead[0] === 0xff && csHead[1] === 0xd8, 'contact sheet is not a JPEG');
    const pngs = fs.readdirSync(stDir).filter(n => n.endsWith('.png')).sort();
    assert(pngs.length === 8, `expected 8 timestamped stills, found ${pngs.length}`);
    for (const n of pngs) {
      const b = fs.readFileSync(path.join(stDir, n));
      assert(b.length > 1024 && b[0] === 0x89 && b[1] === 0x50, `bad PNG still ${n}`);
    }
    const motion = measureSceneMotion(opt.ffmpeg || process.env.FFMPEG || 'ffmpeg', path.join(work, 'runA', 'runA.mp4'), m.width, m.height, m.simulatedMatchSeconds);
    assert(motion.ok, `rendered 3D scene barely changed between start and end of clip (changedFraction=${motion.changedFraction.toFixed(4)}) — frozen video check failed!`);
    log(`  Run A: simTraceSha256=${m.simTraceSha256.slice(0, 16)}... frames=${m.decodedFrames} unique=${m.uniqueFrames} changedFraction=${motion.changedFraction.toFixed(3)} simSec=${m.simulatedMatchSeconds}`);
    return m;
  });

  await runGroup('record-B-fps5-wall-delay-identical-traces', async () => {
    const mA = results['record-A-fps10-complete-and-motion'];
    const mB = await runRecord('runB', ['--record-seconds', String(opt.seconds), '--record-fps', '5',
      '--record-wall-delay-ms', '40']);
    assert(mB.simTicks === mA.simTicks, 'run B simTicks differs');
    assert(mB.simTraceSha256 === mA.simTraceSha256, `simTraceSha256 changed with fps/wall delay! A=${mA.simTraceSha256} B=${mB.simTraceSha256}`);
    assert(mB.eventTraceSha256 === mA.eventTraceSha256, 'eventTraceSha256 changed with fps/wall delay!');
    assert(mB.capturedFrames < mA.capturedFrames, 'fps=5 should capture fewer frames than fps=10 for same sim duration');
    return mB;
  });

  await runGroup('record-C-wing-camera-same-sim-different-pixels', async () => {
    const mA = results['record-A-fps10-complete-and-motion'];
    const mC = await runRecord('runC', ['--record-seconds', String(opt.seconds), '--record-fps', '10', '--record-camera', 'wing']);
    assert(mC.simTraceSha256 === mA.simTraceSha256, 'simTraceSha256 changed when camera view changed');
    assert(mC.eventTraceSha256 === mA.eventTraceSha256, 'eventTraceSha256 changed when camera view changed');
    assert(mC.cameraPolicy === 'wing' && mC.cameraPathId === 'broadcast-camera-view:wing', `camera policy fields wrong: ${mC.cameraPolicy}`);
    const mp4A = path.join(work, 'runA', 'runA.mp4'), mp4C = path.join(work, 'runC', 'runC.mp4');
    assert(fs.existsSync(mp4A) && fs.existsSync(mp4C) && sha256File(mp4A) !== sha256File(mp4C), 'wing camera should produce different video pixels from broadcast camera');
    return mC;
  });

  if (failures.length === 0 && !opt.keep && !opt.artifactDir) {
    try { fs.rmSync(work, { recursive: true, force: true }); } catch { /* best-effort cleanup */ }
  } else {
    log(`Artifacts kept for inspection at ${work}`);
  }
  log(`SUMMARY: ${Object.keys(results).length} passed, ${failures.length} failed`);
  for (const f of failures) console.error(`  - ${f}`);
  process.exit(failures.length ? 1 : 0);
}

main().catch(e => {
  console.error(`FATAL in test_match_recording_aussie: ${e?.stack || e}`);
  process.exit(1);
});
