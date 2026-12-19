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
  /** 'attract' (empty intents, AI vs AI) | 'capture-trace' | 'pressure'. */
  input: 'attract' | 'capture-trace' | 'pressure';
  ticks: number;
  expect?: FixtureExpect;
}

export interface Manifest {
  schemaVersion: number;
  fixtures: Fixture[];
}

// ------------------------------------------------------------------ runner

interface RunResult {
  finalHash: number;
  events: (MatchEvent & { tick: number })[];
  telemetry: { tick: number; hash: number; phase: string; holder: number | null }[];
  metrics: {
    possessionAcquisitions: number;
    possessionChanges: number;
    tackles: number;
    tackleEvents: number;
    scores: [number, number];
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

function intentFor(f: Fixture, tick: number): HumanIntent {
  if (f.input === 'capture-trace') return captureIntent(tick);
  if (f.input === 'pressure' && isPressureFixture(f.setup)) return pressureIntent(f.setup, tick);
  return emptyHumanIntent();
}

export function runFixtureOnce(f: Fixture): RunResult {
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
  sim.start();
  // Fixture setups replace live state (players, ball holder) and must run after
  // start(), matching the vitest specs (tests/cameraMotion.spec.ts).
  if (isPressureFixture(f.setup)) setupPressureFixture(sim, f.setup);

  const events: (MatchEvent & { tick: number })[] = [];
  const telemetry: RunResult['telemetry'] = [];
  const failures: string[] = [];
  let acquisitions = 0;
  let changes = 0;
  let lastHolder: number | null = null;

  for (let t = 0; t < f.ticks; t++) {
    const evs = sim.update(DT, intentFor(f, t));
    for (const e of evs) events.push({ tick: t, ...e });
    if (t % 6 === 0) {
      telemetry.push({
        tick: t,
        hash: hashMatchState(sim.state),
        phase: sim.state.phase,
        holder: sim.state.ball.holderId,
      });
    }
    if (t % 60 === 0) failures.push(...scanState(sim.state, t));
    const holder = sim.state.ball.holderId;
    if (holder !== null && lastHolder === null) acquisitions++;
    if (holder !== null && lastHolder !== null && holder !== lastHolder) changes++;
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
  };
  return { finalHash: hashMatchState(sim.state), events, telemetry, metrics, failures };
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

  const base = `${f.id}`;
  const artifacts = [
    `${base}.events.jsonl`,
    `${base}.telemetry.jsonl`,
    `${base}.run1.json`,
    `${base}.run2.json`,
    `${base}.summary.json`,
  ];
  fs.mkdirSync(outDir, { recursive: true });
  fs.writeFileSync(path.join(outDir, `${base}.events.jsonl`),
    run1.events.map((e) => JSON.stringify(e)).join('\n') + '\n');
  fs.writeFileSync(path.join(outDir, `${base}.telemetry.jsonl`),
    run1.telemetry.map((e) => JSON.stringify(e)).join('\n') + '\n');
  for (const [i, run] of [[1, run1], [2, run2]] as const) {
    fs.writeFileSync(path.join(outDir, `${base}.run${i}.json`), JSON.stringify({
      finalHash: run.finalHash, metrics: run.metrics, failures: run.failures,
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
    presentation: 'disabled',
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
