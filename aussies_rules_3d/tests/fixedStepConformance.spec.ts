import { readFileSync, readdirSync, statSync } from 'node:fs';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { expect, it } from 'vitest';
import { AFL_SETTINGS } from '../src/rules/types';
import { captureIntent } from '../src/sim/captureScenario';
import {
  SPORTS_CONFORMANCE_TICKS,
  SPORTS_FIXED_DT,
  SPORTS_FIXED_HZ,
  SPORTS_MAX_CATCHUP_STEPS,
  SPORTS_SCHED_COUNT,
  SPORTS_SCHEDULE_NAMES,
  hashMatchState,
  sportsFrameSchedule,
  sportsSimFrame,
  sportsSimOverloadLine,
} from '../src/sim/fixedStep';
import { MatchSim, emptyHumanIntent } from '../src/sim/match';

const root = fileURLToPath(new URL('..', import.meta.url));

function walk(dir: string, out: string[] = []): string[] {
  for (const name of readdirSync(dir)) {
    const path = join(dir, name);
    if (statSync(path).isDirectory()) walk(path, out);
    else if (name.endsWith('.ts')) out.push(path);
  }
  return out;
}

it('mirrors the shared C fixed-step constants', () => {
  const header = readFileSync(join(root, '../shared/sports_core/sports_contracts.h'), 'utf8');
  expect(header).toMatch(/#define SPORTS_FIXED_HZ 60/);
  expect(header).toMatch(/#define SPORTS_FIXED_DT \(1\.0f \/ 60\.0f\)/);
  expect(header).toMatch(/#define SPORTS_MAX_CATCHUP_STEPS 4/);
  expect(SPORTS_FIXED_HZ).toBe(60);
  expect(SPORTS_FIXED_DT).toBeCloseTo(1 / 60, 12);
  expect(SPORTS_MAX_CATCHUP_STEPS).toBe(4);
});

it('keeps Math.random out of authoritative sim and rules', () => {
  const hits: string[] = [];
  for (const file of [...walk(join(root, 'src/sim')), ...walk(join(root, 'src/rules'))]) {
    const text = readFileSync(file, 'utf8');
    if (text.includes('Math.random')) hits.push(file);
  }
  expect(hits).toEqual([]);

  const main = readFileSync(join(root, 'src/main.ts'), 'utf8');
  const randomLines = main.split('\n').filter(line => line.includes('Math.random'));
  expect(randomLines.length).toBeGreaterThan(0);
  expect(randomLines.every(line => line.includes('audio.kick'))).toBe(true);
});

it('drops a 500 ms stall, refuses a spiral, and discards pause time', () => {
  const stall = sportsSimFrame(0, 0.5, false);
  expect(stall.steps).toBe(SPORTS_MAX_CATCHUP_STEPS);
  expect(stall.droppedSteps).toBeGreaterThan(20);
  expect(stall.droppedSeconds).toBeGreaterThan(0.3);
  expect(stall.accumulator).toBeGreaterThanOrEqual(0);
  expect(stall.accumulator).toBeLessThan(SPORTS_FIXED_DT);
  const line = sportsSimOverloadLine(stall);
  expect(line).toMatch(/dropped/);
  expect(line).toMatch(/60 Hz/);

  const next = sportsSimFrame(stall.accumulator, SPORTS_FIXED_DT, false);
  expect(next.steps).toBe(1);
  expect(next.droppedSteps).toBe(0);
  expect(sportsSimOverloadLine(next)).toBeNull();

  const paused = sportsSimFrame(0.01, 0.5, true);
  expect(paused.steps).toBe(0);
  expect(paused.paused).toBe(true);
  expect(paused.droppedSteps).toBe(0);
  expect(paused.accumulator).toBeCloseTo(0.01, 12);
  const resumed = sportsSimFrame(paused.accumulator, SPORTS_FIXED_DT, false);
  expect(resumed.steps).toBe(1);
  expect(resumed.droppedSteps).toBe(0);

  expect(sportsSimFrame(0.004, 0, false).steps).toBe(0);
  expect(sportsSimFrame(0.004, -0.2, false).accumulator).toBeCloseTo(0.004, 12);
  expect(sportsSimFrame(0.004, Number.NaN, false).steps).toBe(0);
  expect(sportsSimFrame(0.004, Number.POSITIVE_INFINITY, false).steps).toBe(0);
  expect(sportsSimFrame(Number.NaN, SPORTS_FIXED_DT, false).accumulator).toBe(0);
});

it('covers 60 seconds of ticks at 30/60/120/uncapped/jitter without dropping', () => {
  for (let id = 0; id < SPORTS_SCHED_COUNT; id++) {
    const frames = sportsFrameSchedule(id);
    let acc = 0;
    let ticks = 0;
    for (const dt of frames) {
      const report = sportsSimFrame(acc, dt, false);
      expect(report.droppedSteps, SPORTS_SCHEDULE_NAMES[id]).toBe(0);
      acc = report.accumulator;
      ticks += report.steps;
    }
    expect(ticks, SPORTS_SCHEDULE_NAMES[id]).toBe(SPORTS_CONFORMANCE_TICKS);
    expect(acc).toBeGreaterThanOrEqual(0);
    expect(acc).toBeLessThan(SPORTS_FIXED_DT);
  }
});

function runSeeded(schedule: number): number[] {
  const sim = new MatchSim({ ...AFL_SETTINGS, seed: 11, quarterSeconds: 120 }, 'afl', 0);
  sim.start();
  const frames = sportsFrameSchedule(schedule);
  const hashes: number[] = [];
  let acc = 0;
  let tick = 0;
  for (const dt of frames) {
    const report = sportsSimFrame(acc, dt, false);
    expect(report.droppedSteps).toBe(0);
    acc = report.accumulator;
    for (let i = 0; i < report.steps; i++) {
      sim.update(SPORTS_FIXED_DT, captureIntent(tick));
      hashes.push(hashMatchState(sim.state));
      tick++;
    }
  }
  expect(tick).toBe(SPORTS_CONFORMANCE_TICKS);
  expect(sim.state.players.filter(p => !p.onBench)).toHaveLength(36);
  return hashes;
}

it('keeps one seeded match hash-identical at 30/60/120/uncapped/jitter', () => {
  const reference = runSeeded(1);
  for (let id = 0; id < SPORTS_SCHED_COUNT; id++) {
    if (id === 1) continue;
    const got = runSeeded(id);
    expect(got.length).toBe(reference.length);
    const mismatch = got.findIndex((hash, tick) => hash !== reference[tick]);
    expect(mismatch, `${SPORTS_SCHEDULE_NAMES[id]} first divergent tick`).toBe(-1);
    console.log(`aussie fixed-step ${SPORTS_SCHEDULE_NAMES[id]} hash ${got[got.length - 1]!.toString(16)} matches 60fps (${got.length} ticks)`);
  }
  console.log(`aussie fixed-step 60fps hash ${reference[reference.length - 1]!.toString(16)} (${reference.length} ticks)`);
}, 120_000);

it('pause produces zero ticks and resume is not a giant delta', () => {
  const sim = new MatchSim({ ...AFL_SETTINGS, seed: 11, quarterSeconds: 120 }, 'afl', 0);
  sim.start();
  const before = hashMatchState(sim.state);
  const paused = sportsSimFrame(0.01, 0.5, true);
  expect(paused.steps).toBe(0);
  expect(hashMatchState(sim.state)).toBe(before);
  const resumed = sportsSimFrame(paused.accumulator, SPORTS_FIXED_DT, false);
  expect(resumed.steps).toBe(1);
  sim.update(SPORTS_FIXED_DT, emptyHumanIntent());
  expect(hashMatchState(sim.state)).not.toBe(before);
});
