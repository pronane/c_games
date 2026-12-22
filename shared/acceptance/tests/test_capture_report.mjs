#!/usr/bin/env node
/**
 * #1007 slice 3 tests for shared/acceptance/capture_report.mjs.
 * Synthetic fixtures only (no ffmpeg, no renders): proves the annotated
 * regression report, the fail-closed rules ("missing evidence is never a
 * pass"), baseline comparison and the pinned-scenario contract.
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

function fixture(name, { mutateManifest = {}, frames = 'good', artifacts = 'good', baseline = null, registry = true, seed = 424242, fps = 10, simTicks = 180 } = {}) {
  const dir = path.join(tmp, name);
  fs.mkdirSync(dir, { recursive: true });
  const video = path.join(dir, 'cap.mp4');
  const videoBytes = Buffer.from(`synthetic-video-${name}`);
  fs.writeFileSync(video, videoBytes);
  const framesPath = path.join(dir, 'cap.frames.jsonl');
  if (frames === 'good') {
    const lines = [];
    for (let i = 0; i < 30; i++) lines.push(JSON.stringify({ frame: i, tick: i * 6, simTime: i * 0.1, clock: 60, half: 1 }));
    fs.writeFileSync(framesPath, lines.join('\n') + '\n');
  } else if (frames === 'bad-cadence') {
    const lines = [];
    for (let i = 0; i < 30; i++) lines.push(JSON.stringify({ frame: i, tick: i === 7 ? 999 : i * 6, simTime: i * 0.1, clock: 60, half: 1 }));
    fs.writeFileSync(framesPath, lines.join('\n') + '\n');
  } else if (frames !== 'none') throw new Error(`unknown frames fixture ${frames}`);

  const manifest = {
    schemaVersion: 1,
    repoSha: 'abcdef1234567890',
    sport: 'gaelic-football-3d',
    scenarioId: 'ai-vs-ai-live-match',
    cameraPathId: 'legacy',
    seed,
    mode: 'software',
    renderer: 'rlsw',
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
    simTraceSha256: sha(Buffer.from(`sim-${name}-base`)),
    eventTraceSha256: sha(Buffer.from(`evt-${name}-base`)),
    tracePath: 'cap.mp4.trace.jsonl',
    eventTracePath: 'cap.mp4.events.jsonl',
    frameTracePath: frames === 'none' ? 'absent.frames.jsonl' : 'cap.frames.jsonl',
    artifacts: [
      { kind: 'video', path: 'cap.mp4', sha256: artifacts === 'bad-hash' ? sha(Buffer.from('WRONG')) : sha(videoBytes) },
      { kind: 'frames', path: 'cap.frames.jsonl', sha256: frames === 'none' ? undefined : sha(fs.readFileSync(framesPath)) },
    ],
    ...mutateManifest,
  };
  if (frames === 'none') manifest.artifacts = manifest.artifacts.filter((a) => a.kind !== 'frames');
  fs.writeFileSync(path.join(dir, 'cap.mp4.trace.jsonl'), `sim-${name}-base`);
  fs.writeFileSync(path.join(dir, 'cap.mp4.events.jsonl'), `evt-${name}-base`);
  // sidecar hashes must match manifest hash fields
  manifest.simTraceSha256 = sha(fs.readFileSync(path.join(dir, 'cap.mp4.trace.jsonl')));
  manifest.eventTraceSha256 = sha(fs.readFileSync(path.join(dir, 'cap.mp4.events.jsonl')));

  const manifestPath = path.join(dir, 'cap.mp4.manifest.json');
  fs.writeFileSync(manifestPath, JSON.stringify(manifest, null, 1));
  if (baseline) {
    const b = JSON.parse(JSON.stringify(manifest));
    if (baseline === 'diverged') { b.simTraceSha256 = sha(Buffer.from('other-sim')); b.eventTraceSha256 = sha(Buffer.from('other-evt')); }
    b.seed = seed; b.sport = manifest.sport; b.scenarioId = manifest.scenarioId;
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
  assert.strictEqual(r.report.pass, true);
  assert.strictEqual(r.report.complete, true);
  for (const id of ['manifest-contract', 'artifact-hashes', 'frame-accounting', 'cadence', 'frame-trace-cadence', 'pinned-scenario']) {
    assert.strictEqual(byId(r.report, id).verdict, 'pass', `${id}: ${JSON.stringify(byId(r.report, id))}`);
  }
  assert.ok(r.report.skippedChecks.some((s) => s.id === 'sim-trace-determinism'), 'baseline gap must be listed as skipped, not silently passed');
  ok('clean capture: all required checks pass, baseline gap listed');
}

// 2. missing evidence is never a pass (frames sidecar absent)
{
  const r = run(fixture('no-frames', { frames: 'none' }));
  assert.strictEqual(r.status, 0);
  assert.strictEqual(r.report.pass, false, 'missing evidence must forbid pass');
  assert.strictEqual(r.report.complete, false);
  assert.ok(r.report.missing.some((m) => m.includes('frame trace')), JSON.stringify(r.report.missing));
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

console.log(`capture-report tests passed (${n} cases)`);
fs.rmSync(tmp, { recursive: true, force: true });
