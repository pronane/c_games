#!/usr/bin/env node
/**
 * shared/acceptance/capture_report.mjs — #1007 slice 3.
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
  const dir = path.dirname(path.resolve(manifestPath));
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
    id: 'frame-accounting', verdict: missing.length ? 'skipped' : (problems.length ? 'fail' : 'pass'), required: true,
    expected: 'unique+duplicate == decoded; complete captures decode back exactly',
    observed: haveCounts ? (problems.length ? problems.join('; ') : `captured ${capturedFrames}, decoded ${decodedFrames}, unique ${uniqueFrames}, duplicate ${duplicateFrames}`) : 'counts absent',
    note: complete === false ? 'capture manifest is complete:false (partial run) — accounting checked for internal consistency only' : '',
    annotations: [],
  });
}

/* ---------- check 4: cadence and duplicate mass ---------- */
{
  const problems = [];
  const registry = registryPath ? JSON.parse(fs.readFileSync(registryPath, 'utf8')) : null;
  const defaults = registry?.defaults ?? {};
  const minRatio = defaults.minUniqueFrameRatio ?? 0.05;
  const maxDupSeconds = defaults.maxDuplicateSeconds ?? 4.0;
  const fps = m.actualEncodedFps ?? m.requestedFps;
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
      note: 'count-level screening; per-frame duplicate-run maps arrive with slice 4 pixel analysis',
      annotations: problems.map((note) => ({ frame: null, tick: null, timeSeconds: dupSeconds, note })),
    });
  }
}

/* ---------- check 5: frame-trace cadence (sidecar annotations) ---------- */
{
  const dir = path.dirname(path.resolve(manifestPath));
  const framesRel = arg('--frames') ?? m.frameTracePath ?? (typeof m.artifacts?.[0]?.path === 'string' && m.artifacts[0].path.endsWith('.mp4') ? `${m.artifacts[0].path}.frames.jsonl` : undefined);
  const framesPath = framesRel ? (path.isAbsolute(framesRel) ? framesRel : path.join(dir, framesRel)) : undefined;
  if (!framesPath || !fs.existsSync(framesPath)) {
    missing.push(`frame trace sidecar not found (${framesRel ?? 'no frameTracePath in manifest'}) — tick-cadence annotations unavailable`);
    checks.push({ id: 'frame-trace-cadence', verdict: 'skipped', required: true, expected: 'per-frame ticks advance by ticksPerFrame', observed: 'frame trace unavailable', annotations: [] });
  } else {
    const lines = fs.readFileSync(framesPath, 'utf8').split('\n').filter(Boolean);
    const problems = [];
    const annotations = [];
    const ticksPerFrame = m.ticksPerFrame;
    let prev = null;
    for (let i = 0; i < lines.length; i++) {
      let fr;
      try { fr = JSON.parse(lines[i]); } catch { problems.push(`line ${i + 1}: invalid JSON`); continue; }
      if (fr.frame !== i) problems.push(`frame index ${fr.frame} at line ${i + 1}`);
      if (prev) {
        if (typeof fr.tick === 'number' && typeof prev.tick === 'number') {
          const d = fr.tick - prev.tick;
          const isLast = i === lines.length - 1;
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
      observed: problems.length ? problems.slice(0, 8).join('; ') : `${lines.length} frames, tick cadence clean`,
      annotations: annotations.slice(0, 12),
    });
  }
}

/* ---------- check 6: pinned-scenario identity (registry) ---------- */
let registry = null;
if (registryPath) {
  try { registry = JSON.parse(fs.readFileSync(registryPath, 'utf8')); }
  catch (e) { console.error(`capture-report: registry unreadable: ${e.message}`); process.exit(2); }
  const entry = (registry.scenarios ?? []).find((s) =>
    s.sport === m.sport && s.scenarioId === m.scenarioId && s.cameraPathId === m.cameraPathId && s.seed === m.seed);
  if (!entry) {
    checks.push({
      id: 'pinned-scenario', verdict: 'fail', required: true,
      expected: `sport/scenarioId/cameraPathId/seed match an entry of ${path.basename(registryPath)} (thresholdsVersion ${registry.thresholdsVersion})`,
      observed: `${m.sport}/${m.scenarioId}/${m.cameraPathId}/seed ${m.seed} matches no pinned scenario`,
      note: 'capture jobs must run the pinned matrix; add the scenario to the registry deliberately (never silently)',
      annotations: [],
    });
  } else {
    const dur = m.durationSeconds ?? (Number.isInteger(m.simTicks) ? m.simTicks / 60 : undefined);
    const fps = m.actualEncodedFps ?? m.requestedFps;
    const variant = (entry.variants ?? []).find((v) =>
      Math.abs((v.durationSeconds ?? -1) - (dur ?? -2)) <= 0.75 && (v.fps ?? fps) === fps);
    if (!variant) {
      checks.push({
        id: 'pinned-scenario', verdict: 'fail', required: true,
        expected: `one of variants ${JSON.stringify((entry.variants ?? []).map((v) => ({ durationSeconds: v.durationSeconds, fps: v.fps })))}`,
        observed: `duration ${dur} s at ${fps} fps matches no pinned variant of ${entry.id}`,
        annotations: [],
      });
    } else {
      checks.push({
        id: 'pinned-scenario', verdict: 'pass', required: true,
        expected: `pinned scenario ${entry.id} / variant ${variant.context ?? ''}`,
        observed: `${entry.id}: ${dur} s at ${fps} fps`,
        note: `thresholdsVersion ${registry.thresholdsVersion}`,
        annotations: [],
      });
    }
  }
} else {
  skippedChecks.push({ id: 'pinned-scenario', reason: 'no --registry supplied — capture not matched against the pinned scenario matrix' });
}

/* ---------- check 7: sim-trace determinism vs pinned baseline (slice 5 pins baselines) ---------- */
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
