#!/usr/bin/env tsx
/**
 * #924 M0 — deterministic match-quality scenario runner and telemetry gates.
 *
 * Runs the real MatchSim (src/sim/match.ts) core-only against a versioned
 * fixture manifest (tools/scenarios/manifest.json), and fails closed:
 *
 *   - two independent runs of the same fixture must produce an identical
 *     authoritative event sequence and final state hash;
 *   - NaN/Infinity anywhere in the authoritative state is a failure;
 *   - empty/zero telemetry where the manifest requires a non-zero event is a
 *     failure; skipped fixtures, missing manifests and missing repo SHA too;
 *   - expected event minimums and possession/metric assertions are checked
 *     against the authoritative event stream (regression for #520: recording
 *     metrics are cross-checked against events, never trusted alone).
 *
 * Per fixture it writes (under --out):
 *   <id>.events.jsonl      per-tick authoritative events (tick-prefixed)
 *   <id>.telemetry.jsonl   10 Hz authoritative state digest (hash + clock)
 *   <id>.run1.json/.run2.json  the two run summaries (hashes, metrics)
 *   <id>.summary.json      pass/fail + assertions + metrics + artifact paths
 * and a suite-level suite.summary.json (repo SHA, schema version, toolchain,
 * command line, start/end time, per-fixture pass/fail).
 *
 * Render-side capture is deliberately out of scope for M0 core runs; the
 * summary records `presentation: "disabled"` so a later capture leg can prove
 * presentation-disabled vs presentation-enabled hash parity without changing
 * the fixture format.
 *
 * Usage:
 *   npx tsx tools/scenario_runner.ts --manifest tools/scenarios/manifest.json \
 *        --out scenario-artifacts [--only fixture-id]
 *
 * Docs: docs/SCENARIO_RUNNER.md (commands, schema, artifacts, baselines).
 */
import { execSync } from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { MatchSim, emptyHumanIntent } from '../src/sim/match';
import type { HumanIntent, MatchSettings } from '../src/sim/match';
import { hashMatchState } from '../src/sim/fixedStep';
import type { MatchEvent, MatchState } from '../src/rules/types';
import {
  captureIntent,
  isPressureFixture,
  pressureIntent,
  setupPressureFixture,
} from '../src/sim/captureScenario';
import { BroadcastDirector } from '../src/render/broadcastDirector';
/* #1007 slice 2 — family B/C/D telemetry producers (schema-record shaped). */
import {
  ClusterTracker,
  contactTicksByPlayer,
  motionContactAt,
  teamShapeAt,
} from './acceptance_telemetry';
import type { MotionContactRecord, TeamShapeRecord } from './acceptance_telemetry';

// ---------------------------------------------------------------- manifest

export interface FixtureExpect {
  /** Minimum count per MatchEventType; any missing type must occur at least once. */
  minEvents?: Record<string, number>;
  /** At least one acquisition (null -> holder) must be observed. */
  minPossessionAcquisitions?: number;
  /** At least one change of holder (holder -> different holder) must be observed. */
  minPossessionChanges?: number;
  /** sim.diagnostics.tackles must equal the number of 'tackle' events (#520). */
  tacklesMatchEvents?: boolean;
  /** Bounded distributions: [min, max] per run metric (inclusive). */
  metricBounds?: Record<string, [number, number]>;
  /** #520 cross-checks: named diagnostics must equal the matching event count. */
  crossChecks?: { diagnostics: 'tackles' | 'frees' | 'ballUps' | 'misses' | 'whistles'; event: string }[];
}

export interface Fixture {
  id: string;
  group: 'match' | 'possession' | 'motion' | 'ai';
  description: string;
  seed: number;
  matchOptions: Omit<MatchSettings, 'seed' | 'difficulty'>;
  difficulty: MatchSettings['difficulty'];
  /** 'default' (sim.start), 'capture-trace', or one of the pressure fixtures. */
  setup: string;
  /** 'attract' (empty intents, AI vs AI) | 'capture-trace' | 'pressure' | 'script'. */
  input: 'attract' | 'capture-trace' | 'pressure' | 'script';
  /** Open-loop human-intent script for input 'script'; entries cycle until ticks run out. */
  script?: { ticks: number; moveX?: number; moveZ?: number; sprint?: boolean;
             kickHeld?: boolean; kickReleased?: boolean; handball?: boolean; tackle?: boolean }[];
  ticks: number;
  expect?: FixtureExpect;
}

export interface Manifest {
  schemaVersion: number;
  fixtures: Fixture[];
}

// ------------------------------------------------------------------ runner

function simDiagnosticsSnapshot(run: RunResult, which: string): number {
  return (run.diagnostics as unknown as Record<string, number>)[which] ?? -1;
}

interface RunResult {
  finalHash: number;
  diagnostics: Record<string, number>;
  events: (MatchEvent & { tick: number })[];
  telemetry: (
    | { record: 'stateDigest'; tick: number; hash: number; phase: string; holder: number | null; clock: number; quarter: number }
    | TeamShapeRecord
    | MotionContactRecord
  )[];
  metrics: {
    possessionAcquisitions: number;
    possessionChanges: number;
    tackles: number;
    tackleEvents: number;
    scores: [number, number];
    maxControlledSpeed: number;
    meanControlledSpeed: number;
    controlledDistance: number;
  };
  failures: string[];
}

const DT = 1 / 60;

function isFiniteNumber(n: unknown): n is number {
  return typeof n === 'number' && Number.isFinite(n);
}

function scanState(state: MatchState, tick: number): string[] {
  const bad: string[] = [];
  const check = (v: number, what: string) => {
    if (!isFiniteNumber(v)) bad.push(`tick ${tick}: ${what} is ${v}`);
  };
  check(state.ball.x, 'ball.x');
  check(state.ball.y, 'ball.y');
  check(state.ball.z, 'ball.z');
  for (const p of state.players) {
    check(p.x, `player ${p.id} x`);
    check(p.z, `player ${p.id} z`);
    check(p.vx, `player ${p.id} vx`);
    check(p.vz, `player ${p.id} vz`);
  }
  return bad;
}

function scriptIntent(f: Fixture, tick: number): HumanIntent {
  const script = f.script ?? [];
  const total = script.reduce((a, k) => a + k.ticks, 0) || 1;
  let t = tick % total; /* script entries cycle until ticks run out */
  for (const k of script) {
    if (t < k.ticks) {
      return {
        moveX: k.moveX ?? 0, moveZ: k.moveZ ?? 0, sprint: k.sprint ?? false,
        kickHeld: k.kickHeld ?? false, kickReleased: k.kickReleased ?? false,
        handball: k.handball ?? false, tackle: k.tackle ?? false,
        switchPlayer: false, bounce: false, aimZ: 0,
      };
    }
    t -= k.ticks;
  }
  return emptyHumanIntent();
}

function intentFor(f: Fixture, tick: number): HumanIntent {
  if (f.input === 'capture-trace') return captureIntent(tick);
  if (f.input === 'pressure' && isPressureFixture(f.setup)) return pressureIntent(f.setup, tick);
  if (f.input === 'script') return scriptIntent(f, tick);
  return emptyHumanIntent();
}

export function runFixtureOnce(f: Fixture, presentation: 'disabled' | 'enabled' = 'disabled'): RunResult {
  const settings: MatchSettings = {
    quarterSeconds: f.matchOptions.quarterSeconds,
    quarters: f.matchOptions.quarters,
    interchange: f.matchOptions.interchange,
    rotationCap: f.matchOptions.rotationCap,
    seed: f.seed,
    difficulty: f.difficulty,
  };
  const sim = new MatchSim(settings);
  if (f.input === 'attract') sim.attract = true;
  // A gait script measures one man from start to finish, wherever the ball goes.
  if (f.input === 'script') sim.holdControl = true;
  sim.start();
  // Fixture setups replace live state (players, ball holder) and must run after
  // start(), matching the vitest specs (tests/cameraMotion.spec.ts).
  if (isPressureFixture(f.setup)) setupPressureFixture(sim, f.setup);

  // Presentation leg (#924 parity): attach the engine-independent presentation
  // state machine the game loop (src/main.ts) drives each tick. It consumes
  // (dt, events, state) and must never write authoritative state; the parity
  // assertion in runFixture proves it. DOM/THREE surfaces (Hud, cameras) are
  // pure consumers by construction and are not needed for the hash proof.
  const director = presentation === 'enabled' ? new BroadcastDirector() : null;

  const events: (MatchEvent & { tick: number })[] = [];
  const telemetry: RunResult['telemetry'] = [];
  const failures: string[] = [];
  let acquisitions = 0;
  let changes = 0;
  let lastHolder: number | null = null;
  /* #1007 slice 2: family B/C/D producers share the run's trackers. */
  const clusterTracker = new ClusterTracker();
  let holderSinceTick: number | null = null;
  let holderPrevForSince: number | null = null;
  let speedSum = 0;
  let speedN = 0;
  let maxSpeed = 0;
  let distance = 0;
  let lastCx = 0;
  let lastCz = 0;
  let lastCid = -2;
  let settle = 0;

  for (let t = 0; t < f.ticks; t++) {
    const evs = sim.update(DT, intentFor(f, t));
    if (director) director.update(DT, evs, sim.state, { homeName: 'Home', awayName: 'Away' });
    {
      const cid = sim.controlledId;
      const p = cid >= 0 ? sim.state.players.find((pl) => pl.id === cid) : undefined;
      if (cid !== lastCid) { settle = 20; lastCid = cid; if (p) { lastCx = p.x; lastCz = p.z; } }
      // Control switches inject the new carrier's existing velocity; skip a
      // short settle window so gait metrics measure the scripted input only.
      if (p && settle === 0) {
        const sp = Math.hypot(p.vx, p.vz);
        speedSum += sp; speedN++;
        if (sp > maxSpeed) maxSpeed = sp;
        distance += Math.hypot(p.x - lastCx, p.z - lastCz);
        lastCx = p.x; lastCz = p.z;
      } else if (p && settle > 0) {
        settle--;
        lastCx = p.x; lastCz = p.z;
      }
    }
    for (const e of evs) events.push({ tick: t, ...e });
    if (t % 6 === 0) {
      telemetry.push({
        record: 'stateDigest', /* #1007 shared/acceptance/schema/telemetry.schema.json */
        tick: t,
        hash: hashMatchState(sim.state),
        phase: sim.state.phase,
        holder: sim.state.ball.holderId,
        clock: sim.state.clock.secondsRemaining,
        quarter: sim.state.clock.quarter,
      });
    }
    if (t % 30 === 0) {
      /* #1007 slice 2: family B (team shape) and C/D (motion/contact) records.
         The motion records join the authoritative event stream by (tick, playerId);
         render-side pose fields are listed in `missing`, never faked. */
      telemetry.push(teamShapeAt(sim.state, t, clusterTracker, holderSinceTick));
      const contacts = contactTicksByPlayer(events);
      for (const p of sim.state.players) {
        if (p.onBench) continue;
        telemetry.push(motionContactAt(sim.state, t, p, contacts.get(p.id) ?? []));
      }
    }
    if (t % 60 === 0) failures.push(...scanState(sim.state, t));
    const holder = sim.state.ball.holderId;
    if (holder !== null && lastHolder === null) acquisitions++;
    if (holder !== null && lastHolder !== null && holder !== lastHolder) changes++;
    if (holder !== holderPrevForSince) { holderSinceTick = holder === null ? null : t; holderPrevForSince = holder; }
    if (holder !== null) lastHolder = holder;
    if (failures.length > 20) {
      failures.push(`tick ${t}: aborting scan (too many non-finite values)`);
      break;
    }
  }
  failures.push(...scanState(sim.state, f.ticks));

  const metrics: RunResult['metrics'] = {
    possessionAcquisitions: acquisitions,
    possessionChanges: changes,
    tackles: sim.diagnostics.tackles,
    tackleEvents: events.filter((e) => e.type === 'tackle').length,
    scores: [sim.state.scores[0].total ?? 0, sim.state.scores[1].total ?? 0] as [number, number],
    maxControlledSpeed: maxSpeed,
    meanControlledSpeed: speedN ? speedSum / speedN : 0,
    controlledDistance: distance,
  };
  const diagnostics: Record<string, number> = {
    tackles: sim.diagnostics.tackles,
    frees: sim.diagnostics.frees,
    ballUps: sim.diagnostics.ballUps,
    misses: sim.diagnostics.misses,
    whistles: sim.diagnostics.whistles,
  };
  return { finalHash: hashMatchState(sim.state), events, telemetry, metrics, failures, diagnostics };
}

export interface FixtureSummary {
  id: string;
  group: string;
  pass: boolean;
  reproducible: boolean;
  finalHash: number;
  assertions: { name: string; pass: boolean; detail: string }[];
  metrics: RunResult['metrics'];
  artifacts: string[];
}

export function runFixture(f: Fixture, outDir: string, repoSha: string, wallTimeoutMs = 120000): FixtureSummary {
  const t0 = Date.now();
  const assertions: FixtureSummary['assertions'] = [];
  const run1 = runFixtureOnce(f);
  const run2 = runFixtureOnce(f);
  const run3 = runFixtureOnce(f, 'enabled'); /* #924 presentation parity leg */
  const wall = Date.now() - t0;
  const timeout = wall > wallTimeoutMs;

  const eventsIdentical = JSON.stringify(run1.events) === JSON.stringify(run2.events);
  const reproducible = eventsIdentical && run1.finalHash === run2.finalHash;
  assertions.push({
    name: 'reproducible',
    pass: reproducible,
    detail: `hashes ${run1.finalHash} vs ${run2.finalHash}; events ${eventsIdentical ? 'identical' : 'DIVERGED'}`,
  });
  assertions.push({ name: 'finite-state', pass: run1.failures.length === 0 && run2.failures.length === 0,
    detail: run1.failures.concat(run2.failures).slice(0, 5).join('; ') || 'all sampled values finite' });
  assertions.push({ name: 'no-timeout', pass: !timeout, detail: `${wall} ms (limit ${wallTimeoutMs})` });
  assertions.push({ name: 'telemetry-nonempty', pass: run1.telemetry.length > 0,
    detail: `${run1.telemetry.length} samples at 10 Hz` });
  const parityHash = run1.finalHash === run3.finalHash;
  const parityEvents = JSON.stringify(run1.events) === JSON.stringify(run3.events);
  assertions.push({
    name: 'presentation-hash-parity (#924)',
    pass: parityHash && parityEvents,
    detail: `core hash ${run1.finalHash} vs presentation hash ${run3.finalHash}; events ${parityEvents ? 'identical' : 'DIVERGED'}`,
  });

  const exp = f.expect ?? {};
  for (const [key, min] of Object.entries(exp.minEvents ?? {})) {
    // Keys are either a MatchEventType ("tackle") or "type:text" ("stat:kick").
    const [type, text] = key.split(':');
    const n = run1.events.filter((e) => e.type === type && (text === undefined || e.text === text)).length;
    assertions.push({ name: `event:${key}>=${min}`, pass: n >= min, detail: `observed ${n}` });
  }
  if (exp.minPossessionAcquisitions !== undefined) {
    assertions.push({ name: 'possession-acquisitions', pass: run1.metrics.possessionAcquisitions >= exp.minPossessionAcquisitions,
      detail: `observed ${run1.metrics.possessionAcquisitions}` });
  }
  if (exp.minPossessionChanges !== undefined) {
    assertions.push({ name: 'possession-changes', pass: run1.metrics.possessionChanges >= exp.minPossessionChanges,
      detail: `observed ${run1.metrics.possessionChanges}` });
  }
  if (exp.tacklesMatchEvents) {
    assertions.push({ name: 'tackles-match-events (#520)', pass: run1.metrics.tackles === run1.metrics.tackleEvents,
      detail: `diagnostics.tackles=${run1.metrics.tackles} tackle events=${run1.metrics.tackleEvents}` });
  }
  for (const [key, [lo, hi]] of Object.entries(exp.metricBounds ?? {})) {
    const v = (run1.metrics as unknown as Record<string, number | [number, number]>)[key];
    const num = Array.isArray(v) ? Math.max(...v) : v;
    const ok = typeof num === 'number' && Number.isFinite(num) && num >= lo && num <= hi;
    assertions.push({ name: `metric:${key} in [${lo}, ${hi}]`, pass: ok, detail: `observed ${num}` });
  }
  for (const cc of exp.crossChecks ?? []) {
    const diag = simDiagnosticsSnapshot(run1, cc.diagnostics);
    const types = cc.event.split('|');
    const n = run1.events.filter((e) => types.includes(e.type)).length;
    assertions.push({ name: `cross-check:${cc.diagnostics}==${cc.event} (#520)`, pass: diag === n,
      detail: `diagnostics.${cc.diagnostics}=${diag} ${cc.event} events=${n}` });
  }

  const base = `${f.id}`;
  const artifacts = [
    `${base}.events.jsonl`,
    `${base}.telemetry.jsonl`,
    `${base}.run1.json`,
    `${base}.run2.json`,
    `${base}.run3.presentation.json`,
    `${base}.summary.json`,
  ];
  fs.mkdirSync(outDir, { recursive: true });
  fs.writeFileSync(path.join(outDir, `${base}.events.jsonl`),
    run1.events.map((e) => JSON.stringify(e)).join('\n') + '\n');
  fs.writeFileSync(path.join(outDir, `${base}.telemetry.jsonl`),
    run1.telemetry.map((e) => JSON.stringify(e)).join('\n') + '\n');
  for (const [name, run] of [['run1', run1], ['run2', run2], ['run3.presentation', run3]] as const) {
    fs.writeFileSync(path.join(outDir, `${base}.${name}.json`), JSON.stringify({
      finalHash: run.finalHash, metrics: run.metrics, failures: run.failures,
      diagnostics: run.diagnostics,
    }, null, 2));
  }

  const pass = assertions.every((a) => a.pass);
  const summary: FixtureSummary = {
    id: f.id, group: f.group, pass, reproducible, finalHash: run1.finalHash,
    assertions, metrics: run1.metrics, artifacts,
  };
  fs.writeFileSync(path.join(outDir, `${base}.summary.json`), JSON.stringify({
    schemaVersion: 1, repoSha, fixture: f, ...summary,
  }, null, 2));
  return summary;
}

// -------------------------------------------------------------------- CLI

function repoShaOrDie(): string {
  let sha = '';
  try {
    sha = execSync('git rev-parse HEAD', { cwd: path.resolve(fileURLToPath(import.meta.url), '../../..'), stdio: ['ignore', 'pipe', 'ignore'] }).toString().trim();
  } catch { /* fall through */ }
  if (!sha && process.env.GITHUB_SHA) sha = process.env.GITHUB_SHA;
  if (!sha) {
    console.error('FAIL-CLOSED: cannot determine repository SHA');
    process.exit(2);
  }
  return sha;
}

function main(): void {
  const argv = process.argv.slice(2);
  const arg = (name: string, def: string): string => {
    const i = argv.indexOf(name);
    return i >= 0 && argv[i + 1] ? argv[i + 1] : def;
  };
  const manifestPath = arg('--manifest', 'tools/scenarios/manifest.json');
  const outDir = arg('--out', 'scenario-artifacts');
  const only = arg('--only', '');

  if (!fs.existsSync(manifestPath)) {
    console.error(`FAIL-CLOSED: manifest missing: ${manifestPath}`);
    process.exit(2);
  }
  const manifest = JSON.parse(fs.readFileSync(manifestPath, 'utf8')) as Manifest;
  if (manifest.schemaVersion !== 1) {
    console.error(`FAIL-CLOSED: unsupported schemaVersion ${manifest.schemaVersion}`);
    process.exit(2);
  }
  const fixtures = manifest.fixtures.filter((f) => !only || f.id === only);
  if (fixtures.length === 0) {
    console.error(`FAIL-CLOSED: no fixtures selected (only=${only || 'none'})`);
    process.exit(2);
  }

  const repoSha = repoShaOrDie();
  const startedAt = new Date().toISOString();
  const command = ['scenario_runner.ts', ...argv].join(' ');
  const results: FixtureSummary[] = [];
  for (const f of fixtures) {
    process.stdout.write(`scenario ${f.id} (${f.group}) ... `);
    const s = runFixture(f, outDir, repoSha);
    results.push(s);
    console.log(s.pass ? `ok (hash ${s.finalHash})` : 'FAIL');
    if (!s.pass) for (const a of s.assertions.filter((x) => !x.pass)) console.log(`  - ${a.name}: ${a.detail}`);
  }

  const suite = {
    schemaVersion: 1,
    repoSha,
    command,
    toolchain: { node: process.version, platform: `${process.platform}-${process.arch}` },
    renderer: 'none (core-only)',
    presentation: 'parity-proven', /* every fixture asserts core vs presentation hash parity */
    startedAt,
    endedAt: new Date().toISOString(),
    pass: results.length > 0 && results.every((r) => r.pass),
    fixtures: results.map((r) => ({ id: r.id, pass: r.pass, finalHash: r.finalHash })),
  };
  fs.mkdirSync(outDir, { recursive: true });
  fs.writeFileSync(path.join(outDir, 'suite.summary.json'), JSON.stringify(suite, null, 2));
  console.log(`\nsuite ${suite.pass ? 'PASS' : 'FAIL'} — ${results.length} fixtures, sha ${repoSha}`);
  process.exit(suite.pass ? 0 : 1);
}

if (process.argv[1] && process.argv[1].endsWith('scenario_runner.ts')) main();
