#!/usr/bin/env node
/**
 * shared/acceptance/capture_report.mjs — #1007 slices 3 + 4.
 *
 * Produce an ANNOTATED REGRESSION REPORT for one rendered capture (the
 * continuous unedited MP4 + its manifest/sidecars from docs/MATCH_RECORDING.md).
 * Zero npm dependencies; fail-closed: missing evidence is never a pass.
 *
 *   node shared/acceptance/capture_report.mjs \
 *     --manifest <out.mp4.manifest.json> \
 *     [--frames <out.frames.jsonl>]        (default: manifest frameTracePath / <mp4>.frames.jsonl) \
 *     [--baseline <pinned-manifest.json>]  (same-seed pinned capture for trace-hash comparison) \
 *     [--registry <capture_scenarios.json>](pinned scenario matrix + versioned thresholds) \
 *     --out <out.capture-report.json> [--gate]
 *
 * Exit codes: 0 report written (evidence mode; see report.pass). With --gate,
 * 1 = report written but pass:false. 2 = contract/usage error (fail closed,
 * no report silently produced). 3 = bad CLI usage.
 *
 * Checks: manifest-contract, artifact-hashes, frame-accounting, cadence,
 * frame-trace-cadence, camera-jumps (slice 4), ball-visibility (slice 4),
 * target-loss (slice 4), player-visibility (slice 4), landing-context
 * (slice 4 — the Aussie landing-context switch defect class), pinned-scenario,
 * sim-trace-determinism (baseline). A check is required when it is in the
 * matched registry entry's `checks` list (default: all slice-3/4 checks
 * except landing-context); a required check whose evidence is unavailable
 * lands in `missing` and forbids `pass`. Out-of-scope checks land in
 * `skippedChecks` with a reason.
 *
 * This is a regression SCREENING artifact. Family E acceptance verdicts and
 * human review live in result.schema.json / the AcceptanceReport (slice 5).
 */
import fs from 'node:fs';
import path from 'node:path';
import crypto from 'node:crypto';

const USAGE = `usage: node shared/acceptance/capture_report.mjs --manifest <m.json> [--frames <f.jsonl>] [--baseline <m.json>] [--registry <capture_scenarios.json>] --out <report.json> [--gate]`;
const arg = (name) => {
  const i = process.argv.indexOf(name);
  return i >= 0 ? process.argv[i + 1] : undefined;
};
const has = (name) => process.argv.includes(name);

const manifestPath = arg('--manifest');
const outPath = arg('--out');
if (!manifestPath || !outPath) { console.error(USAGE); process.exit(3); }
if (!fs.existsSync(manifestPath)) { console.error(`capture-report: manifest not found: ${manifestPath}`); process.exit(2); }

const registryPath = arg('--registry');
const baselinePath = arg('--baseline');
const gate = has('--gate');

let m;
try { m = JSON.parse(fs.readFileSync(manifestPath, 'utf8')); }
catch (e) { console.error(`capture-report: manifest is not valid JSON: ${e.message}`); process.exit(2); }

const SPORTS = ['gaelic-football-3d', 'hurling-3d', 'aussie-rules-3d'];
const MODES = ['software', 'gpu'];
const ARTIFACT_KINDS = ['video', 'frames', 'overlay', 'report'];
const checks = [];
const skippedChecks = [];
const missing = [];

const sha256File = (p) => crypto.createHash('sha256').update(fs.readFileSync(p)).digest('hex');

/* ---------- registry (pinned scenarios + versioned thresholds) ---------- */
let registry = null;
let registryEntry = null;
if (registryPath) {
  try { registry = JSON.parse(fs.readFileSync(registryPath, 'utf8')); }
  catch (e) { console.error(`capture-report: registry unreadable: ${e.message}`); process.exit(2); }
  registryEntry = (registry.scenarios ?? []).find((s) =>
    s.sport === m.sport && s.scenarioId === m.scenarioId && s.cameraPathId === m.cameraPathId && s.seed === m.seed) ?? null;
}
const T = { ...(registry?.defaults ?? {}) };
const REQUIRED_DEFAULT = ['camera-jumps', 'ball-visibility', 'target-loss', 'player-visibility'];
const requiredIds = new Set(registryEntry?.checks ?? registry?.defaultChecks ?? REQUIRED_DEFAULT);
const isRequired = (id) => requiredIds.has(id) || ['manifest-contract', 'artifact-hashes', 'frame-accounting', 'cadence', 'frame-trace-cadence', 'pinned-scenario'].includes(id);

/* ---------- frame sidecar parse (shared by the frame checks) ---------- */
const dir = path.dirname(path.resolve(manifestPath));
const framesRel = arg('--frames') ?? m.frameTracePath ?? (typeof m.artifacts?.[0]?.path === 'string' && m.artifacts[0].path.endsWith('.mp4') ? `${m.artifacts[0].path}.frames.jsonl` : undefined);
const framesPath = framesRel ? (path.isAbsolute(framesRel) ? framesRel : path.join(dir, framesRel)) : undefined;
let frameRows = null;
if (framesPath && fs.existsSync(framesPath)) {
  frameRows = [];
  for (const [i, line] of fs.readFileSync(framesPath, 'utf8').split('\n').filter(Boolean).entries()) {
    try { frameRows.push(JSON.parse(line)); }
    catch { frameRows.push({ __badLine: i + 1 }); }
  }
}
const fps = m.actualEncodedFps ?? m.requestedFps;

/** Annotate contiguous runs of frame indices failing `pred`. */
function runsOf(rows, pred) {
  const runs = [];
  let start = -1;
  for (let i = 0; i < rows.length; i++) {
    if (pred(rows[i], i)) { if (start < 0) start = i; }
    else if (start >= 0) { runs.push([start, i - 1]); start = -1; }
  }
  if (start >= 0) runs.push([start, rows.length - 1]);
  return runs;
}
const runAnnotations = (rows, runs, why, limit = 8) => runs.slice(0, limit).map(([a, b]) => ({
  frame: rows[a]?.frame ?? a,
  tick: rows[a]?.tick ?? null,
  timeSeconds: rows[a]?.simTime ?? null,
  note: `${why}: frames ${rows[a]?.frame ?? a}..${rows[b]?.frame ?? b} (${b - a + 1} frames)`,
}));

/* ---------- check 1: manifest contract (capture.schema.json required fields) ---------- */
{
  const required = ['schemaVersion', 'repoSha', 'sport', 'scenarioId', 'cameraPathId', 'mode', 'artifacts', 'missing'];
  const problems = [];
  for (const k of required) if (!(k in m)) problems.push(`missing required field '${k}'`);
  if ('sport' in m && !SPORTS.includes(m.sport)) problems.push(`sport '${m.sport}' not in ${SPORTS.join('/')}`);
  if ('mode' in m && !MODES.includes(m.mode)) problems.push(`mode '${m.mode}' not in software/gpu`);
  if ('repoSha' in m && !/^[0-9a-f]{7,40}$/.test(m.repoSha)) problems.push(`repoSha '${m.repoSha}' not hex 7-40`);
  if ('artifacts' in m) {
    if (!Array.isArray(m.artifacts) || m.artifacts.length < 1) problems.push('artifacts must be a non-empty array');
    else for (const a of m.artifacts) {
      if (!a || typeof a.kind !== 'string' || !ARTIFACT_KINDS.includes(a.kind)) problems.push(`artifact kind '${a && a.kind}' invalid`);
      if (!a || typeof a.path !== 'string' || !a.path) problems.push('artifact entry missing path');
    }
  }
  checks.push({
    id: 'manifest-contract', verdict: problems.length ? 'fail' : 'pass', required: true,
    expected: 'capture.schema.json required fields present and well-formed',
    observed: problems.length ? problems.join('; ') : 'ok',
    note: 'contracts validated independently by shared/acceptance/validate_capture_manifest.mjs in CI',
    annotations: [],
  });
}

/* ---------- check 2: artifact hashes on disk ---------- */
{
  const problems = [];
  for (const a of m.artifacts ?? []) {
    const p = path.isAbsolute(a.path) ? a.path : path.join(dir, a.path);
    if (!fs.existsSync(p)) { problems.push(`artifact missing on disk: ${a.path}`); continue; }
    if (typeof a.sha256 === 'string' && /^[0-9a-f]{64}$/.test(a.sha256)) {
      const got = sha256File(p);
      if (got !== a.sha256) problems.push(`artifact ${a.path}: sha256 ${got.slice(0, 12)}… != declared ${a.sha256.slice(0, 12)}…`);
    }
  }
  for (const k of ['simTraceSha256', 'eventTraceSha256']) {
    const sidecar = k === 'simTraceSha256' ? m.tracePath : m.eventTracePath;
    const want = m[k];
    if (want && sidecar) {
      const p = path.isAbsolute(sidecar) ? sidecar : path.join(dir, sidecar);
      if (!fs.existsSync(p)) problems.push(`${k} sidecar missing on disk: ${sidecar}`);
      else {
        const got = sha256File(p);
        if (got !== want) problems.push(`${k}: sidecar file hash ${got.slice(0, 12)}… != manifest ${want.slice(0, 12)}…`);
      }
    }
  }
  checks.push({
    id: 'artifact-hashes', verdict: problems.length ? 'fail' : 'pass', required: true,
    expected: 'every artifact and trace sidecar exists with the declared sha256',
    observed: problems.length ? problems.join('; ') : `${(m.artifacts ?? []).length} artifact(s) + trace sidecars verified`,
    annotations: [],
  });
}

/* ---------- check 3: frame accounting ---------- */
{
  const problems = [];
  const { capturedFrames, decodedFrames, uniqueFrames, duplicateFrames, expectedEncodedFrames, complete } = m;
  const haveCounts = [capturedFrames, decodedFrames, uniqueFrames, duplicateFrames].every((v) => Number.isInteger(v) && v >= 0);
  if (!haveCounts) {
    missing.push('frame accounting counts (capturedFrames/decodedFrames/uniqueFrames/duplicateFrames) absent from manifest');
  } else {
    if (uniqueFrames + duplicateFrames !== decodedFrames) problems.push(`uniqueFrames ${uniqueFrames} + duplicateFrames ${duplicateFrames} != decodedFrames ${decodedFrames}`);
    if (complete === true) {
      if (!(decodedFrames === capturedFrames && decodedFrames > 0)) problems.push(`complete capture must have decodedFrames == capturedFrames > 0 (got ${decodedFrames}/${capturedFrames})`);
      if (Number.isInteger(expectedEncodedFrames) && capturedFrames !== expectedEncodedFrames) problems.push(`capturedFrames ${capturedFrames} != expectedEncodedFrames ${expectedEncodedFrames}`);
    }
  }
  checks.push({
    id: 'frame-accounting', verdict: !haveCounts ? 'skipped' : (problems.length ? 'fail' : 'pass'), required: true,
    expected: 'unique+duplicate == decoded; complete captures decode back exactly',
    observed: haveCounts ? (problems.length ? problems.join('; ') : `captured ${capturedFrames}, decoded ${decodedFrames}, unique ${uniqueFrames}, duplicate ${duplicateFrames}`) : 'counts absent',
    note: complete === false ? 'capture manifest is complete:false (partial run) — accounting checked for internal consistency only' : '',
    annotations: [],
  });
}

/* ---------- check 4: cadence and duplicate mass ---------- */
{
  const problems = [];
  const minRatio = T.minUniqueFrameRatio ?? 0.05;
  const maxDupSeconds = T.maxDuplicateSeconds ?? 4.0;
  const { decodedFrames, uniqueFrames, duplicateFrames } = m;
  if (!Number.isFinite(fps) || fps <= 0) {
    missing.push('actualEncodedFps/requestedFps absent — cadence thresholds cannot be evaluated');
    checks.push({ id: 'cadence', verdict: 'skipped', required: true, expected: `unique ratio >= ${minRatio}; duplicate seconds <= ${maxDupSeconds}`, observed: 'fps absent', annotations: [] });
  } else if (!Number.isInteger(decodedFrames) || !Number.isInteger(uniqueFrames) || !Number.isInteger(duplicateFrames)) {
    missing.push('frame counts absent — cadence thresholds cannot be evaluated');
    checks.push({ id: 'cadence', verdict: 'skipped', required: true, expected: `unique ratio >= ${minRatio}; duplicate seconds <= ${maxDupSeconds}`, observed: 'counts absent', annotations: [] });
  } else {
    const ratio = decodedFrames > 0 ? uniqueFrames / decodedFrames : 0;
    const dupSeconds = duplicateFrames / fps;
    if (ratio < minRatio) problems.push(`unique frame ratio ${ratio.toFixed(3)} < ${minRatio}`);
    if (dupSeconds > maxDupSeconds) problems.push(`duplicate seconds ${dupSeconds.toFixed(2)} > ${maxDupSeconds}`);
    checks.push({
      id: 'cadence', verdict: problems.length ? 'fail' : 'pass', required: true,
      expected: `unique ratio >= ${minRatio}; duplicate seconds <= ${maxDupSeconds} (thresholdsVersion ${registry?.thresholdsVersion ?? 1})`,
      observed: `unique ratio ${ratio.toFixed(3)}, duplicate seconds ${dupSeconds.toFixed(2)} (${duplicateFrames} frames at ${fps} fps)`,
      note: 'count-level screening; per-frame duplicate-run maps arrive with later pixel analysis',
      annotations: problems.map((note) => ({ frame: null, tick: null, timeSeconds: dupSeconds, note })),
    });
  }
}

/* ---------- check 5: frame-trace cadence (sidecar annotations) ---------- */
if (!frameRows) {
  missing.push(`frame trace sidecar not found (${framesRel ?? 'no frameTracePath in manifest'}) — frame-level annotations unavailable`);
  checks.push({ id: 'frame-trace-cadence', verdict: 'skipped', required: true, expected: 'per-frame ticks advance by ticksPerFrame', observed: 'frame trace unavailable', annotations: [] });
} else {
  const problems = [];
  const annotations = [];
  const ticksPerFrame = m.ticksPerFrame;
  let prev = null;
  for (let i = 0; i < frameRows.length; i++) {
    const fr = frameRows[i];
    if (fr.__badLine) { problems.push(`line ${fr.__badLine}: invalid JSON`); continue; }
    if (fr.frame !== i) problems.push(`frame index ${fr.frame} at line ${i + 1}`);
    if (prev) {
      if (typeof fr.tick === 'number' && typeof prev.tick === 'number') {
        const d = fr.tick - prev.tick;
        const isLast = i === frameRows.length - 1;
        if (d <= 0) { problems.push(`tick did not advance at frame ${fr.frame}`); annotations.push({ frame: fr.frame, tick: fr.tick, timeSeconds: fr.simTime ?? null, note: `tick ${prev.tick} -> ${fr.tick}` }); }
        else if (Number.isInteger(ticksPerFrame) && ticksPerFrame > 0 && d !== ticksPerFrame && !(isLast && d < ticksPerFrame)) {
          problems.push(`tick delta ${d} != ticksPerFrame ${ticksPerFrame} at frame ${fr.frame}`);
          annotations.push({ frame: fr.frame, tick: fr.tick, timeSeconds: fr.simTime ?? null, note: `tick delta ${d}, expected ${ticksPerFrame}${isLast ? ' (final partial step allowed)' : ''}` });
        }
      }
      if (typeof fr.simTime === 'number' && typeof prev.simTime === 'number' && fr.simTime < prev.simTime) {
        problems.push(`simTime went backwards at frame ${fr.frame}`);
        annotations.push({ frame: fr.frame, tick: fr.tick ?? null, timeSeconds: fr.simTime, note: `simTime ${prev.simTime} -> ${fr.simTime}` });
      }
    }
    prev = fr;
  }
  checks.push({
    id: 'frame-trace-cadence', verdict: problems.length ? 'fail' : 'pass', required: true,
    expected: `frame indices 0..n-1; per-frame ticks advance by ticksPerFrame=${ticksPerFrame ?? '60/fps'} (final partial step allowed); simTime monotonic`,
    observed: problems.length ? problems.slice(0, 8).join('; ') : `${frameRows.length} frames, tick cadence clean`,
    annotations: annotations.slice(0, 12),
  });
}

/* ---------- slice 4 helpers: sidecar field locations ---------- */
const rowCamPos = (r) => (Array.isArray(r.camPos) && r.camPos.length === 3 && r.camPos.every(Number.isFinite)) ? r.camPos : null;
const rowCamTarget = (r) => (Array.isArray(r.camTarget) && r.camTarget.length === 3 && r.camTarget.every(Number.isFinite)) ? r.camTarget : null;
const rowBall = (r) => {
  if (Array.isArray(r.ballRender) && r.ballRender.length === 3 && r.ballRender.every(Number.isFinite)) return r.ballRender; // C render-space ball
  if (Array.isArray(r.ball) && r.ball.length === 3 && r.ball.every(Number.isFinite)) return r.ball; // Aussie sim/render-space ball
  return null;
};
/** NDC visibility per the house safe-region rule (captureVisibility.ts): |x|,|y| <= 0.78, z <= 1. */
const NDC_SAFE = 0.78;
function rowBallNdc(r) {
  if (Array.isArray(r.ballNdc) && r.ballNdc.length === 3 && r.ballNdc.every(Number.isFinite)) return r.ballNdc;
  if (Array.isArray(r.ballScreen) && r.ballScreen.length === 2 && r.ballScreen.every(Number.isFinite)) {
    const w = m.width ?? m.videoWidth, h = m.height ?? m.videoHeight;
    if (!(w > 0 && h > 0)) return 'need-size';
    return [(r.ballScreen[0] / w) * 2 - 1, 1 - (r.ballScreen[1] / h) * 2, 0];
  }
  return null;
}
const ndcVisible = (ndc) => Math.abs(ndc[0]) <= NDC_SAFE && Math.abs(ndc[1]) <= NDC_SAFE && ndc[2] <= 1;

/* ---------- check 6: camera jumps (slice 4) ---------- */
{
  const req = isRequired('camera-jumps');
  const rows = frameRows?.filter((r) => rowCamPos(r)) ?? null;
  const maxCamSpeed = T.maxCameraSpeedMetresPerSec ?? 80;
  const maxTargetSpeed = T.maxTargetSpeedMetresPerSec ?? 120;
  const maxFovSpeed = T.maxFovySpeedDegPerSec ?? 90;
  if (!rows || rows.length < 2 || !Number.isFinite(fps)) {
    if (req) {
      missing.push('per-frame camPos (or fps) absent — camera-jump checks cannot run');
      checks.push({ id: 'camera-jumps', verdict: 'skipped', required: true, expected: `camera speed <= ${maxCamSpeed} m/s; target speed <= ${maxTargetSpeed} m/s; fovy speed <= ${maxFovSpeed} deg/s`, observed: 'camPos sidecar data unavailable', annotations: [] });
    } else {
      skippedChecks.push({ id: 'camera-jumps', reason: 'not required for this pinned scenario and no camPos sidecar data' });
    }
  } else {
    const problems = [];
    const annotations = [];
    let maxCam = 0, maxTgt = 0, maxFov = 0;
    for (let i = 1; i < rows.length; i++) {
      const a = rows[i - 1], b = rows[i];
      const pa = rowCamPos(a), pb = rowCamPos(b);
      const camSpeed = Math.hypot(pb[0] - pa[0], pb[1] - pa[1], pb[2] - pa[2]) * fps;
      maxCam = Math.max(maxCam, camSpeed);
      if (camSpeed > maxCamSpeed) {
        problems.push(`camera teleport ${camSpeed.toFixed(1)} m/s at frame ${b.frame}`);
        annotations.push({ frame: b.frame, tick: b.tick ?? null, timeSeconds: b.simTime ?? null, note: `camera position jumped ${camSpeed.toFixed(1)} m/s (limit ${maxCamSpeed})` });
      }
      const ta = rowCamTarget(a), tb = rowCamTarget(b);
      if (ta && tb) {
        const tgtSpeed = Math.hypot(tb[0] - ta[0], tb[1] - ta[1], tb[2] - ta[2]) * fps;
        maxTgt = Math.max(maxTgt, tgtSpeed);
        if (tgtSpeed > maxTargetSpeed) {
          problems.push(`camera target snap ${tgtSpeed.toFixed(1)} m/s at frame ${b.frame}`);
          annotations.push({ frame: b.frame, tick: b.tick ?? null, timeSeconds: b.simTime ?? null, note: `camera target jumped ${tgtSpeed.toFixed(1)} m/s (limit ${maxTargetSpeed})` });
        }
      }
      if (Number.isFinite(a.fovy) && Number.isFinite(b.fovy)) {
        const fovSpeed = Math.abs(b.fovy - a.fovy) * fps;
        maxFov = Math.max(maxFov, fovSpeed);
        if (fovSpeed > maxFovSpeed) {
          problems.push(`framing snap ${fovSpeed.toFixed(1)} deg/s at frame ${b.frame}`);
          annotations.push({ frame: b.frame, tick: b.tick ?? null, timeSeconds: b.simTime ?? null, note: `fovy changed ${fovSpeed.toFixed(1)} deg/s (limit ${maxFovSpeed})` });
        }
      }
    }
    checks.push({
      id: 'camera-jumps', verdict: problems.length ? 'fail' : 'pass', required: req,
      expected: `camera speed <= ${maxCamSpeed} m/s; target speed <= ${maxTargetSpeed} m/s; fovy speed <= ${maxFovSpeed} deg/s (thresholdsVersion ${registry?.thresholdsVersion ?? 1})`,
      observed: problems.length ? problems.slice(0, 8).join('; ') : `max camera ${maxCam.toFixed(1)} m/s, target ${maxTgt.toFixed(1)} m/s, fovy ${maxFov.toFixed(1)} deg/s over ${rows.length} frames`,
      annotations: annotations.slice(0, 12),
    });
  }
}

/* ---------- check 7: ball visibility (slice 4) ---------- */
{
  const req = isRequired('ball-visibility');
  const minRatio = T.minBallVisibleRatio ?? 0.85;
  const rows = frameRows ?? [];
  const ndcs = rows.map((r) => ({ row: r, ndc: rowBallNdc(r) }));
  const needSize = ndcs.some((x) => x.ndc === 'need-size');
  const usable = ndcs.filter((x) => Array.isArray(x.ndc));
  if (!usable.length || usable.length < rows.length) {
    const why = needSize ? 'ballScreen present but manifest width/height absent' : 'per-frame ball NDC/screen position absent';
    if (req) {
      missing.push(`ball visibility cannot be evaluated: ${why}`);
      checks.push({ id: 'ball-visibility', verdict: 'skipped', required: true, expected: `ball inside the ${NDC_SAFE} NDC safe region for >= ${(minRatio * 100).toFixed(0)}% of frames`, observed: why, annotations: [] });
    } else {
      skippedChecks.push({ id: 'ball-visibility', reason: `not required for this pinned scenario and ${why}` });
    }
  } else {
    const hidden = usable.filter((x) => !ndcVisible(x.ndc));
    const ratio = 1 - hidden.length / usable.length;
    const runs = runsOf(usable, (x) => !ndcVisible(x.ndc));
    const annotations = runAnnotations(usable.map((x) => x.row), runs, 'ball outside safe region');
    const problems = [];
    if (ratio < minRatio) problems.push(`ball visible ratio ${ratio.toFixed(3)} < ${minRatio}`);
    checks.push({
      id: 'ball-visibility', verdict: problems.length ? 'fail' : 'pass', required: req,
      expected: `ball inside the ${NDC_SAFE} NDC safe region (captureVisibility.ts rule) for >= ${(minRatio * 100).toFixed(0)}% of frames`,
      observed: `visible ${((ratio) * 100).toFixed(1)}% of ${usable.length} frames; longest hidden run ${runs.length ? Math.max(...runs.map(([a, b]) => b - a + 1)) : 0} frames`,
      annotations,
    });
  }
}

/* ---------- check 8: target loss (slice 4) ---------- */
{
  const req = isRequired('target-loss');
  const maxDist = T.maxTargetDistanceMetres ?? 30;
  const maxSeconds = T.maxTargetLossSeconds ?? 2.0;
  const rows = (frameRows ?? []).filter((r) => rowCamTarget(r) && rowBall(r));
  if (rows.length < 2 || !Number.isFinite(fps)) {
    if (req) {
      missing.push('per-frame camTarget + ball position (or fps) absent — target-loss checks cannot run');
      checks.push({ id: 'target-loss', verdict: 'skipped', required: true, expected: `camera target within ${maxDist} m of the ball except runs under ${maxSeconds} s`, observed: 'camTarget/ball sidecar data unavailable', annotations: [] });
    } else {
      skippedChecks.push({ id: 'target-loss', reason: 'not required for this pinned scenario and no camTarget/ball sidecar data' });
    }
  } else {
    const far = (r) => {
      const t = rowCamTarget(r), b = rowBall(r);
      return Math.hypot(t[0] - b[0], t[1] - b[1], t[2] - b[2]) > maxDist;
    };
    const runs = runsOf(rows, far);
    const minRun = Math.ceil(maxSeconds * fps);
    const longRuns = runs.filter(([a, b]) => b - a + 1 >= minRun);
    const annotations = runAnnotations(rows, longRuns, `camera target off the play (>${maxDist} m)`);
    checks.push({
      id: 'target-loss', verdict: longRuns.length ? 'fail' : 'pass', required: req,
      expected: `camera target within ${maxDist} m of the ball; no off-play run longer than ${maxSeconds} s`,
      observed: longRuns.length ? longRuns.map(([a, b]) => `frames ${rows[a].frame}..${rows[b].frame} (${((b - a + 1) / fps).toFixed(1)} s)`).slice(0, 6).join('; ') : `${runs.length} short deviation(s), none over ${maxSeconds} s`,
      annotations,
    });
  }
}

/* ---------- check 9: player visibility (slice 4) ---------- */
{
  const req = isRequired('player-visibility');
  const minRatio = T.minPlayerVisibleRatio ?? 0.85;
  const rows = (frameRows ?? []).filter((r) => Number.isInteger(r.playersOnField) && Number.isInteger(r.playersVisible));
  if (!rows.length) {
    if (req) {
      missing.push('per-frame playersOnField/playersVisible absent — player visibility cannot be evaluated');
      checks.push({ id: 'player-visibility', verdict: 'skipped', required: true, expected: `mean visible-player ratio >= ${minRatio}`, observed: 'player visibility sidecar data unavailable', annotations: [] });
    } else {
      skippedChecks.push({ id: 'player-visibility', reason: 'not required for this pinned scenario and no player-visibility sidecar data' });
    }
  } else {
    let sum = 0, worst = 1, worstRow = null;
    for (const r of rows) {
      const ratio = r.playersOnField > 0 ? r.playersVisible / r.playersOnField : 1;
      sum += ratio;
      if (ratio < worst) { worst = ratio; worstRow = r; }
    }
    const mean = sum / rows.length;
    const problems = [];
    if (mean < minRatio) problems.push(`mean player visibility ${mean.toFixed(3)} < ${minRatio}`);
    const annotations = mean < minRatio && worstRow ? [{
      frame: worstRow.frame ?? null, tick: worstRow.tick ?? null, timeSeconds: worstRow.simTime ?? null,
      note: `worst frame: ${worstRow.playersVisible}/${worstRow.playersOnField} on-field players in the ${NDC_SAFE} NDC safe region`,
    }] : [];
    checks.push({
      id: 'player-visibility', verdict: problems.length ? 'fail' : 'pass', required: req,
      expected: `mean on-field players inside the ${NDC_SAFE} NDC safe region >= ${(minRatio * 100).toFixed(0)}% (thresholdsVersion ${registry?.thresholdsVersion ?? 1})`,
      observed: `mean ${(mean * 100).toFixed(1)}% over ${rows.length} frames, worst ${(worst * 100).toFixed(1)}%`,
      note: 'source: on-field players projected to NDC by the recorder (all on-field players for C, all on-field players for the Aussie bridge)',
      annotations,
    });
  }
}

/* ---------- check 10: landing-context switch defect class (slice 4, Aussie rig) ---------- */
{
  const req = isRequired('landing-context');
  const rows = (frameRows ?? []).filter((r) => r.camera && typeof r.camera === 'object');
  const maxLandingHidden = T.maxLandingHiddenFrames ?? 0;
  const maxContextHidden = T.maxContextHiddenFrames ?? 0;
  if (!rows.length) {
    if (req) {
      missing.push('per-frame rig diagnostics (camera.landingVisible/contextVisible) absent — landing-context checks cannot run');
      checks.push({ id: 'landing-context', verdict: 'skipped', required: true, expected: `landing hidden frames <= ${maxLandingHidden}; context-hidden frames <= ${maxContextHidden}`, observed: 'recorder emits no rig diagnostics', annotations: [] });
    } else {
      skippedChecks.push({ id: 'landing-context', reason: 'not applicable to this camera policy (no BroadcastCamera rig diagnostics in the sidecar)' });
    }
  } else {
    const landingBad = rows.filter((r) => r.camera.landingVisible === false);
    const contextBad = rows.filter((r) => Number.isInteger(r.camera.contextPlayers) && Number.isInteger(r.camera.contextVisible) && r.camera.contextVisible < r.camera.contextPlayers);
    const correctionsTotal = rows.length ? (rows[rows.length - 1].camera.emergencyCorrections ?? 0) : 0;
    const problems = [];
    if (landingBad.length > maxLandingHidden) problems.push(`landing point hidden on ${landingBad.length} frames (limit ${maxLandingHidden})`);
    if (contextBad.length > maxContextHidden) problems.push(`context players hidden on ${contextBad.length} frames (limit ${maxContextHidden})`);
    const annotations = [
      ...runAnnotations(rows, runsOf(rows, (r) => r.camera.landingVisible === false), 'landing point outside the frame'),
      ...runAnnotations(rows, runsOf(rows, (r) => Number.isInteger(r.camera.contextPlayers) && Number.isInteger(r.camera.contextVisible) && r.camera.contextVisible < r.camera.contextPlayers), 'context player(s) outside the frame'),
    ];
    if (correctionsTotal > 0) annotations.push({ frame: null, tick: null, timeSeconds: null, note: `emergency camera corrections observed: ${correctionsTotal} (tracked, not gated — cameraMotion.spec allows corrections when poses stay finite)` });
    checks.push({
      id: 'landing-context', verdict: problems.length ? 'fail' : 'pass', required: req,
      expected: `landing hidden frames <= ${maxLandingHidden}; context-hidden frames <= ${maxContextHidden} (the #491/#672 landing-context switch defect class; mirrors cameraMotion.spec gates)`,
      observed: problems.length ? problems.join('; ') : `landing hidden ${landingBad.length}, context hidden ${contextBad.length} over ${rows.length} frames`,
      note: 'source: BroadcastCamera rig diagnostics per captured frame (landingVisible/contextVisible/contextPlayers/emergencyCorrections)',
      annotations: annotations.slice(0, 12),
    });
  }
}

/* ---------- visual-review-eligibility (#1049): is this picture the real game? ---------- */
if (m.renderProbe && typeof m.renderProbe === 'object') {
  const problems = [];
  if (m.renderProbe.channelOrderOk !== true) problems.push('captured colours are wrong (red/blue swap or similar)');
  if (m.renderProbe.shadersActive !== true) problems.push("the renderer did not run the game's shaders");
  checks.push({
    id: 'visual-review-eligibility', verdict: problems.length ? 'fail' : 'pass', required: true,
    expected: 'render probe reads back true colours and an active shader, so the video shows the real game',
    observed: problems.length ? `${problems.join('; ')} - do not judge models, lighting or animation from this video` : `true colours, shaders active (${m.renderer ?? 'renderer not stated'})`,
    note: 'simulation and event traces stay valid either way',
    annotations: [],
  });
} else {
  skippedChecks.push({ id: 'visual-review-eligibility', reason: 'manifest has no renderProbe - picture correctness was not measured' });
}

/* ---------- check 11: pinned-scenario identity (registry) ---------- */
if (registry) {
  if (!registryEntry) {
    checks.push({
      id: 'pinned-scenario', verdict: 'fail', required: true,
      expected: `sport/scenarioId/cameraPathId/seed match an entry of ${path.basename(registryPath)} (thresholdsVersion ${registry.thresholdsVersion})`,
      observed: `${m.sport}/${m.scenarioId}/${m.cameraPathId}/seed ${m.seed} matches no pinned scenario`,
      note: 'capture jobs must run the pinned matrix; add the scenario to the registry deliberately (never silently)',
      annotations: [],
    });
  } else {
    const dur = m.durationSeconds ?? (Number.isInteger(m.simTicks) ? m.simTicks / 60 : undefined);
    /* fps is a measured float on some recorders (Aussie actualEncodedFps comes from
     * ffmpeg's banner), so match the recorder's own contract tolerance (0.05 fps,
     * record_match.mjs) instead of exact equality. */
    const variant = (registryEntry.variants ?? []).find((v) =>
      Math.abs((v.durationSeconds ?? -1) - (dur ?? -2)) <= 0.75 && Math.abs((v.fps ?? fps) - fps) <= 0.05);
    if (!variant) {
      checks.push({
        id: 'pinned-scenario', verdict: 'fail', required: true,
        expected: `one of variants ${JSON.stringify((registryEntry.variants ?? []).map((v) => ({ durationSeconds: v.durationSeconds, fps: v.fps })))}`,
        observed: `duration ${dur} s at ${fps} fps matches no pinned variant of ${registryEntry.id}`,
        annotations: [],
      });
    } else {
      checks.push({
        id: 'pinned-scenario', verdict: 'pass', required: true,
        expected: `pinned scenario ${registryEntry.id} / variant ${variant.context ?? ''}`,
        observed: `${registryEntry.id}: ${dur} s at ${fps} fps`,
        note: `thresholdsVersion ${registry.thresholdsVersion}`,
        annotations: [],
      });
    }
  }
} else {
  skippedChecks.push({ id: 'pinned-scenario', reason: 'no --registry supplied — capture not matched against the pinned scenario matrix' });
}

/* ---------- check 12: sim-trace determinism vs pinned baseline (slice 5 pins baselines) ---------- */
if (baselinePath) {
  if (!fs.existsSync(baselinePath)) { console.error(`capture-report: baseline not found: ${baselinePath}`); process.exit(2); }
  const b = JSON.parse(fs.readFileSync(baselinePath, 'utf8'));
  if (b.seed !== m.seed || b.sport !== m.sport || b.scenarioId !== m.scenarioId) {
    skippedChecks.push({ id: 'sim-trace-determinism', reason: `baseline is ${b.sport}/${b.scenarioId}/seed ${b.seed}, capture is ${m.sport}/${m.scenarioId}/seed ${m.seed} — not comparable` });
  } else {
    const problems = [];
    const annotations = [];
    for (const k of ['simTraceSha256', 'eventTraceSha256']) {
      if (m[k] && b[k] && m[k] !== b[k]) {
        problems.push(`${k} diverged from pinned baseline`);
        annotations.push({ frame: null, tick: null, timeSeconds: null, note: `${k}: baseline ${b[k].slice(0, 16)}… vs capture ${m[k].slice(0, 16)}…` });
      }
    }
    checks.push({
      id: 'sim-trace-determinism', verdict: problems.length ? 'fail' : 'pass', required: true,
      expected: 'simTraceSha256 and eventTraceSha256 identical to the pinned same-seed baseline',
      observed: problems.length ? problems.join('; ') : 'trace hashes match the pinned baseline',
      note: 'trace hashes cover per-60Hz-sim-tick records and are capture-fps/camera independent',
      annotations,
    });
  }
} else {
  skippedChecks.push({ id: 'sim-trace-determinism', reason: 'no pinned baseline supplied (per-sport baselines land with slice 5) — determinism not evaluated' });
}

/* ---------- assemble + self-validate + write ---------- */
{
  const anyFail = checks.some((c) => c.verdict === 'fail');
  const anyMissing = missing.length > 0;
  const report = {
    schemaVersion: 1,
    kind: 'captureRegressionReport',
    generatedAt: new Date().toISOString(),
    repoSha: m.repoSha,
    sport: m.sport,
    scenarioId: m.scenarioId,
    cameraPathId: m.cameraPathId,
    seed: Number.isInteger(m.seed) ? m.seed : null,
    captureManifest: {
      path: manifestPath,
      sha256: sha256File(manifestPath),
      complete: typeof m.complete === 'boolean' ? m.complete : null,
    },
    thresholdsVersion: registry?.thresholdsVersion ?? 1,
    checks,
    skippedChecks,
    missing,
    complete: !anyMissing,
    pass: !anyFail && !anyMissing,
  };

  // fail-closed self-check against capture-report.schema.json (required fields + enums)
  const schema = JSON.parse(fs.readFileSync(path.join(path.dirname(new URL(import.meta.url).pathname), 'schema/capture-report.schema.json'), 'utf8'));
  const selfProblems = [];
  for (const k of schema.required) if (!(k in report)) selfProblems.push(`report missing '${k}'`);
  if (report.kind !== 'captureRegressionReport') selfProblems.push('kind mismatch');
  if (!SPORTS.includes(report.sport)) selfProblems.push('sport enum');
  for (const c of report.checks) if (!['pass', 'fail', 'skipped'].includes(c.verdict)) selfProblems.push(`bad verdict on ${c.id}`);
  if (selfProblems.length) { console.error(`capture-report: self-validation failed: ${selfProblems.join('; ')}`); process.exit(2); }

  fs.mkdirSync(path.dirname(path.resolve(outPath)), { recursive: true });
  fs.writeFileSync(outPath, JSON.stringify(report, null, 1) + '\n');
  console.log(`capture-report: ${report.pass ? 'PASS' : 'FINDINGS'} (complete=${report.complete}) -> ${outPath}`);
  for (const c of checks) if (c.verdict !== 'pass') console.log(`  ${c.verdict.toUpperCase()} ${c.id}: ${c.observed ?? ''}`);
  for (const s of skippedChecks) console.log(`  SKIPPED ${s.id}: ${s.reason}`);
  for (const miss of missing) console.log(`  MISSING ${miss}`);
  if (gate && !report.pass) process.exit(1);
  process.exit(0);
}
