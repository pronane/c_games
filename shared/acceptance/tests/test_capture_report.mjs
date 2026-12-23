#!/usr/bin/env node
/**
 * #1007 slices 3 + 4 tests for shared/acceptance/capture_report.mjs.
 * Synthetic fixtures only (no ffmpeg, no renders): proves the annotated
 * regression report, the fail-closed rules ("missing evidence is never a
 * pass"), baseline comparison, the pinned-scenario contract, and the
 * camera/player/ball visibility + landing-context defect-class checks.
 *
 *   node shared/acceptance/tests/test_capture_report.mjs
 */
import assert from 'node:assert';
import { spawnSync } from 'node:child_process';
import crypto from 'node:crypto';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';

const ROOT = path.resolve(path.dirname(new URL(import.meta.url).pathname), '..', '..', '..');
const TOOL = path.join(ROOT, 'shared', 'acceptance', 'capture_report.mjs');
const REGISTRY = path.join(ROOT, 'shared', 'acceptance', 'capture_scenarios.json');

const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'cap-report-test-'));
const sha = (buf) => crypto.createHash('sha256').update(buf).digest('hex');

function frameLine(i, kind) {
  const base = {
    frame: i, tick: i * 6, simTime: Number((i * 0.1).toFixed(3)), clock: 60, half: 1,
    ballRender: [i * 0.5, 0.5, 4], ballNdc: [0.1, 0.1, 0.5],
    camPos: [i * 0.5, 12, 5], camTarget: [i * 0.5, 1, 4], fovy: 46,
    playersOnField: 30, playersVisible: 28,
  };
  if (kind === 'jump' && i === 7) base.camPos = [200, 12, 5];
  if (kind === 'ball-hidden' && i >= 10 && i <= 25) base.ballNdc = [0.95, 0.95, 0.5];
  if (kind === 'target-loss' && i >= 5 && i <= 25) base.camTarget = [i * 0.5 + 90, 1, 4];
  if (kind === 'players-low') base.playersVisible = 5;
  if (kind === 'landing') base.camera = { landingVisible: !(i >= 3 && i <= 8), contextVisible: 4, contextPlayers: 4, emergencyCorrections: 2, playerExcluded: false };
  if (kind === 'landing-ok') base.camera = { landingVisible: true, contextVisible: 4, contextPlayers: 4, emergencyCorrections: 0, playerExcluded: false };
  return JSON.stringify(base);
}

function fixture(name, { frames = 'good', artifacts = 'good', baseline = null, registry = true, seed = 424242, fps = 10, simTicks = 180, mutateManifest = {}, frameKind = null, aussie = false } = {}) {
  const dir = path.join(tmp, name);
  fs.mkdirSync(dir, { recursive: true });
  const video = path.join(dir, 'cap.mp4');
  const videoBytes = Buffer.from(`synthetic-video-${name}`);
  fs.writeFileSync(video, videoBytes);
  const framesPath = path.join(dir, 'cap.frames.jsonl');
  if (frames === 'good') {
    const lines = [];
    for (let i = 0; i < 30; i++) lines.push(frameLine(i, frameKind));
    fs.writeFileSync(framesPath, lines.join('\n') + '\n');
  } else if (frames === 'bad-cadence') {
    const lines = [];
    for (let i = 0; i < 30; i++) lines.push(frameLine(i, frameKind).replace(`"tick":${i * 6}`, `"tick":${i === 7 ? 999 : i * 6}`));
    fs.writeFileSync(framesPath, lines.join('\n') + '\n');
  } else if (frames !== 'none') throw new Error(`unknown frames fixture ${frames}`);

  const manifest = {
    schemaVersion: 1,
    repoSha: 'abcdef1234567890',
    sport: aussie ? 'aussie-rules-3d' : 'gaelic-football-3d',
    scenarioId: 'ai-vs-ai-live-match',
    cameraPathId: aussie ? 'broadcast-camera-view:broadcast' : 'fixed-broadcast-side',
    seed: aussie ? 20261030 : seed,
    mode: 'software',
    renderer: aussie ? 'swiftshader' : 'rlsw',
    width: 960, height: 540,
    durationSeconds: 3,
    simTicks,
    ticksPerFrame: 6,
    requestedFps: fps,
    actualEncodedFps: fps,
    expectedEncodedFrames: 30,
    capturedFrames: 30,
    decodedFrames: 30,
    uniqueFrames: artifacts === 'dup-heavy' ? 1 : 24,
    duplicateFrames: artifacts === 'dup-heavy' ? 29 : 6,
    complete: true,
    missing: [],
    tracePath: 'cap.mp4.trace.jsonl',
    eventTracePath: 'cap.mp4.events.jsonl',
    frameTracePath: frames === 'none' ? 'absent.frames.jsonl' : 'cap.frames.jsonl',
    artifacts: [
      { kind: 'video', path: 'cap.mp4', sha256: artifacts === 'bad-hash' ? sha(Buffer.from('WRONG')) : sha(videoBytes) },
      ...(frames === 'none' ? [] : [{ kind: 'frames', path: 'cap.frames.jsonl', sha256: sha(fs.readFileSync(framesPath)) }]),
    ],
    ...mutateManifest,
  };
  fs.writeFileSync(path.join(dir, 'cap.mp4.trace.jsonl'), `sim-${name}-base`);
  fs.writeFileSync(path.join(dir, 'cap.mp4.events.jsonl'), `evt-${name}-base`);
  manifest.simTraceSha256 = sha(fs.readFileSync(path.join(dir, 'cap.mp4.trace.jsonl')));
  manifest.eventTraceSha256 = sha(fs.readFileSync(path.join(dir, 'cap.mp4.events.jsonl')));

  const manifestPath = path.join(dir, 'cap.mp4.manifest.json');
  fs.writeFileSync(manifestPath, JSON.stringify(manifest, null, 1));
  if (baseline) {
    const b = JSON.parse(JSON.stringify(manifest));
    if (baseline === 'diverged') { b.simTraceSha256 = sha(Buffer.from('other-sim')); b.eventTraceSha256 = sha(Buffer.from('other-evt')); }
    fs.writeFileSync(path.join(dir, 'baseline.json'), JSON.stringify(b, null, 1));
    return { dir, manifestPath, baselinePath: path.join(dir, 'baseline.json'), registry };
  }
  return { dir, manifestPath, baselinePath: null, registry };
}

function run(f, extra = []) {
  const out = path.join(f.dir, 'report.json');
  const args = [TOOL, '--manifest', f.manifestPath, '--out', out];
  if (f.baselinePath) args.push('--baseline', f.baselinePath);
  if (f.registry) args.push('--registry', REGISTRY);
  args.push(...extra);
  const r = spawnSync(process.execPath, args, { encoding: 'utf8' });
  return { status: r.status, stdout: r.stdout, stderr: r.stderr, report: fs.existsSync(out) ? JSON.parse(fs.readFileSync(out, 'utf8')) : null };
}

const byId = (report, id) => report.checks.find((c) => c.id === id);

let n = 0;
const ok = (label) => { n++; console.log(`  ok ${label}`); };

// 1. clean capture passes every required check
{
  const r = run(fixture('clean'));
  assert.strictEqual(r.status, 0, r.stderr);
  assert.strictEqual(r.report.pass, true, JSON.stringify(r.report.checks, null, 1));
  assert.strictEqual(r.report.complete, true);
  for (const id of ['manifest-contract', 'artifact-hashes', 'frame-accounting', 'cadence', 'frame-trace-cadence', 'camera-jumps', 'ball-visibility', 'target-loss', 'player-visibility', 'pinned-scenario']) {
    assert.strictEqual(byId(r.report, id).verdict, 'pass', `${id}: ${JSON.stringify(byId(r.report, id))}`);
  }
  assert.ok(r.report.skippedChecks.some((s) => s.id === 'sim-trace-determinism'), 'baseline gap must be listed as skipped, not silently passed');
  assert.ok(r.report.skippedChecks.some((s) => s.id === 'landing-context'), 'C sports must not require landing-context (skipped as not applicable)');
  ok('clean capture: all required checks pass, baseline gap listed');
}

// 2. missing evidence is never a pass (frames sidecar absent)
{
  const r = run(fixture('no-frames', { frames: 'none' }));
  assert.strictEqual(r.status, 0);
  assert.strictEqual(r.report.pass, false, 'missing evidence must forbid pass');
  assert.strictEqual(r.report.complete, false);
  assert.ok(r.report.missing.some((mm) => mm.includes('frame trace')), JSON.stringify(r.report.missing));
  assert.strictEqual(byId(r.report, 'frame-trace-cadence').verdict, 'skipped');
  ok('missing frame trace: pass=false (missing evidence is never a pass)');
}

// 3. frame-accounting violation is a finding
{
  const r = run(fixture('bad-counts', { mutateManifest: { uniqueFrames: 5, duplicateFrames: 5 } }));
  assert.strictEqual(r.report.pass, false);
  assert.strictEqual(byId(r.report, 'frame-accounting').verdict, 'fail');
  ok('unique+duplicate != decoded: frame-accounting fails');
}

// 4. artifact hash mismatch is annotated
{
  const r = run(fixture('bad-artifact', { artifacts: 'bad-hash' }));
  assert.strictEqual(r.report.pass, false);
  const c = byId(r.report, 'artifact-hashes');
  assert.strictEqual(c.verdict, 'fail');
  assert.ok(String(c.observed).includes('sha256'), 'must name the hash mismatch');
  ok('artifact sha256 mismatch: artifact-hashes fails with the hash named');
}

// 5. tick-cadence violation is annotated with frame/tick
{
  const r = run(fixture('bad-ticks', { frames: 'bad-cadence' }));
  assert.strictEqual(r.report.pass, false);
  const c = byId(r.report, 'frame-trace-cadence');
  assert.strictEqual(c.verdict, 'fail');
  assert.ok(c.annotations.length >= 1, 'cadence findings must carry annotations');
  assert.strictEqual(c.annotations[0].frame, 7);
  assert.ok(c.annotations[0].note.includes('tick delta'), JSON.stringify(c.annotations[0]));
  ok('tick-cadence break: annotated with frame 7 + tick delta');
}

// 6. duplicate mass over threshold fails cadence
{
  const r = run(fixture('dup-heavy', { artifacts: 'dup-heavy' }));
  assert.strictEqual(r.report.pass, false);
  const c = byId(r.report, 'cadence');
  assert.strictEqual(c.verdict, 'fail');
  assert.ok(c.annotations.length >= 1 && c.annotations[0].timeSeconds > 0);
  ok('duplicate mass over threshold: cadence fails with time annotation');
}

// 7. baseline comparison: match passes, divergence fails with annotated hashes
{
  const good = run(fixture('base-match', { baseline: 'match' }));
  assert.strictEqual(byId(good.report, 'sim-trace-determinism').verdict, 'pass');
  assert.strictEqual(good.report.pass, true, JSON.stringify(good.report.checks));
  const bad = run(fixture('base-diverge', { baseline: 'diverged' }));
  assert.strictEqual(bad.report.pass, false);
  const c = byId(bad.report, 'sim-trace-determinism');
  assert.strictEqual(c.verdict, 'fail');
  assert.ok(c.annotations.length === 2 && c.annotations[0].note.includes('simTraceSha256'));
  ok('pinned baseline: match passes, diverged trace hashes fail with annotations');
}

// 8. unpinned capture fails against the registry
{
  const r = run(fixture('unpinned', { seed: 999 }));
  assert.strictEqual(r.report.pass, false);
  assert.strictEqual(byId(r.report, 'pinned-scenario').verdict, 'fail');
  ok('capture outside the pinned matrix: pinned-scenario fails');

// 8b. measured-fps float drift: within recorder tolerance (0.05) passes, beyond fails
{
  const drift = run(fixture('fps-drift', { mutateManifest: { actualEncodedFps: 9.99 } }));
  assert.strictEqual(byId(drift.report, 'pinned-scenario').verdict, 'pass', JSON.stringify(drift.report.checks.find(c => c.id === 'pinned-scenario')));
  const off = run(fixture('fps-off', { mutateManifest: { actualEncodedFps: 9.5 } }));
  assert.strictEqual(byId(off.report, 'pinned-scenario').verdict, 'fail');
  ok('pinned variant fps match: 0.05 tolerance for measured fps, beyond fails');

// 8c. pinned baselines on disk must match a registry scenario (sport/scenarioId/seed/cameraPathId)
{
  const registry = JSON.parse(fs.readFileSync(REGISTRY, 'utf8'));
  const baseDir = path.join(ROOT, 'shared', 'acceptance', 'pinned_baselines');
  const files = fs.readdirSync(baseDir).filter((f) => f.endsWith('.json'));
  assert.ok(files.length >= 3, `expected >=3 pinned baselines, found ${files.length}`);
  for (const f of files) {
    const b = JSON.parse(fs.readFileSync(path.join(baseDir, f), 'utf8'));
    const hit = registry.scenarios.find((s) => s.sport === b.sport && s.scenarioId === b.scenarioId && s.seed === b.seed);
    assert.ok(hit, `${f}: no registry scenario matches sport=${b.sport} scenarioId=${b.scenarioId} seed=${b.seed}`);
    assert.strictEqual(b.cameraPathId, hit.cameraPathId, `${f}: cameraPathId ${b.cameraPathId} != registry ${hit.cameraPathId}`);
    assert.ok(/^[0-9a-f]{64}$/.test(b.simTraceSha256), `${f}: simTraceSha256 not sha256 hex`);
    assert.ok(/^[0-9a-f]{64}$/.test(b.eventTraceSha256), `${f}: eventTraceSha256 not sha256 hex`);
  }
  ok('pinned baselines match registry scenarios (sport/cameraPathId/hashes)');
}
}
}

// 9. --gate flips the exit code for CI gating (slice 7)
{
  const f = fixture('gate-case', { frames: 'none' });
  const r = run(f, ['--gate']);
  assert.strictEqual(r.status, 1, 'gate must exit 1 on findings');
  ok('--gate: exit 1 on findings (evidence mode stays exit 0)');
}

// 10. unreadable manifest fails closed with exit 2 and no report
{
  const dir = path.join(tmp, 'bad-json');
  fs.mkdirSync(dir, { recursive: true });
  const mp = path.join(dir, 'm.json');
  fs.writeFileSync(mp, '{not json');
  const r = spawnSync(process.execPath, [TOOL, '--manifest', mp, '--out', path.join(dir, 'report.json')], { encoding: 'utf8' });
  assert.strictEqual(r.status, 2);
  assert.ok(!fs.existsSync(path.join(dir, 'report.json')), 'no report may be written on contract error');
  ok('unreadable manifest: exit 2, no report written');
}

// 11. camera teleport is annotated with frame/tick/time
{
  const r = run(fixture('cam-jump', { frameKind: 'jump' }));
  assert.strictEqual(r.report.pass, false);
  const c = byId(r.report, 'camera-jumps');
  assert.strictEqual(c.verdict, 'fail');
  assert.ok(c.annotations.some((a) => a.frame === 7 && /camera position jumped/.test(a.note)), JSON.stringify(c.annotations));
  ok('camera teleport: annotated with frame 7 + jump speed');
}

// 12. ball hidden outside the safe region fails ball-visibility
{
  const r = run(fixture('ball-hidden', { frameKind: 'ball-hidden' }));
  assert.strictEqual(r.report.pass, false);
  const c = byId(r.report, 'ball-visibility');
  assert.strictEqual(c.verdict, 'fail');
  assert.ok(c.annotations.some((a) => /ball outside safe region/.test(a.note)), JSON.stringify(c.annotations));
  ok('ball hidden for 16 frames: ball-visibility fails with annotated run');
}

// 13. sustained camera target loss is annotated as a run
{
  const r = run(fixture('target-loss', { frameKind: 'target-loss' }));
  assert.strictEqual(r.report.pass, false);
  const c = byId(r.report, 'target-loss');
  assert.strictEqual(c.verdict, 'fail');
  assert.ok(c.annotations.some((a) => /off the play/.test(a.note)), JSON.stringify(c.annotations));
  ok('target off the play for 2.1 s: target-loss fails with annotated run');
}

// 14. low player visibility fails player-visibility
{
  const r = run(fixture('players-low', { frameKind: 'players-low' }));
  assert.strictEqual(r.report.pass, false);
  const c = byId(r.report, 'player-visibility');
  assert.strictEqual(c.verdict, 'fail');
  assert.ok(c.annotations.length >= 1 && /safe region/.test(c.annotations[0].note));
  ok('players mostly off-frame: player-visibility fails with worst-frame annotation');
}

// 15. landing-context switch defect class (Aussie rig diagnostics)
{
  const bad = run(fixture('landing-bad', { frameKind: 'landing', aussie: true }));
  assert.strictEqual(bad.report.pass, false, JSON.stringify(bad.report.checks));
  const c = byId(bad.report, 'landing-context');
  assert.strictEqual(c.verdict, 'fail');
  assert.ok(c.annotations.some((a) => /landing point outside the frame/.test(a.note)), JSON.stringify(c.annotations));
  assert.ok(c.annotations.some((a) => /emergency camera corrections/.test(a.note)), 'corrections must be annotated');
  const good = run(fixture('landing-good', { frameKind: 'landing-ok', aussie: true }));
  assert.strictEqual(byId(good.report, 'landing-context').verdict, 'pass');
  assert.strictEqual(good.report.pass, true, JSON.stringify(good.report.checks));
  ok('landing-context switch: hidden landing frames fail + corrections annotated; clean rig passes');
}

// 16. landing-context required but data absent = missing evidence (fail closed)
{
  const r = run(fixture('landing-missing', { aussie: true }));
  assert.strictEqual(r.report.pass, false);
  assert.strictEqual(byId(r.report, 'landing-context').verdict, 'skipped');
  assert.ok(r.report.missing.some((mm) => mm.includes('landing-context')), JSON.stringify(r.report.missing));
  ok('landing-context required (Aussie) with no rig data: missing evidence forbids pass');
}

// 17. visual-review eligibility (#1049): a capture may only stand as visual evidence if its probe passed
{
  const probe = (channelOrderOk, shadersActive) => ({ renderProbe: { channelOrderOk, shadersActive, visualReviewEligible: channelOrderOk && shadersActive, red: [220, 30, 20], green: [30, 210, 40], blue: [20, 40, 230], shader: shadersActive ? [255, 128, 0] : [90, 0, 0] } });
  const good = run(fixture('probe-good', { mutateManifest: probe(true, true) }));
  assert.strictEqual(byId(good.report, 'visual-review-eligibility').verdict, 'pass');
  assert.strictEqual(good.report.pass, true, JSON.stringify(good.report.checks));
  for (const [name, colour, shaders] of [['probe-swapped', false, true], ['probe-no-shaders', true, false]]) {
    const bad = run(fixture(name, { mutateManifest: probe(colour, shaders) }));
    assert.strictEqual(byId(bad.report, 'visual-review-eligibility').verdict, 'fail', name);
    assert.strictEqual(bad.report.pass, false, name);
  }
  const none = run(fixture('probe-absent'));
  assert.ok(none.report.skippedChecks.some((s) => s.id === 'visual-review-eligibility'), 'absent probe must be listed as skipped');
  ok('visual-review eligibility: swapped colours or inactive shaders fail; absent probe is listed as skipped');
}

console.log(`capture-report tests passed (${n} cases)`);
fs.rmSync(tmp, { recursive: true, force: true });
