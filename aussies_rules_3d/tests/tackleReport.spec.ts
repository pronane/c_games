import { it, expect } from 'vitest';
import { TackleProbe } from '../src/sim/tackleProbe';
import { summariseTackleFunnel as report, summariseTackleSeeds } from '../tools/tackle_funnel.mjs';
it('distinguishes missing, absent carrier/proximity, ineligible pressure and uncommitted eligibility', () => {
  expect(report(null).available).toBe(false);
  const p = new TackleProbe();
  expect(report(p.snapshot()).observation).toBe('no carrier-held observations');
  p.heldTicks = 10;
  expect(report(p.snapshot()).observation).toContain('no defender within 5m');
  p.pressureTicks = 5; p.record('cooldown');
  expect(report(p.snapshot()).observation).toContain('no eligible');
  p.record('eligible'); p.record('commitWait');
  expect(report(p.snapshot()).observation).toBe('eligibility observed, no committed attempt');
  expect(report(p.snapshot()).pressureFractionOfHeldTicks).toBe(0.5);
});
it('retains attempt outcomes without mutating source or requiring a tackle quota', () => {
  const p = new TackleProbe(); p.heldTicks = 2; p.pressureTicks = 1;
  p.record('attempt'); p.record('miss');
  const r = report(p.snapshot()); expect(r.observation).toBe('attempts observed');
  expect(r.units).toContain('Not unique opportunities');
  r.counts!.miss = 99; expect(p.counts.miss).toBe(1);
});
it('rejects corrupt counters and incomplete outcomes', () => {
  const p = new TackleProbe(); p.pressureTicks = 1;
  expect(() => report(p.snapshot())).toThrow('Invalid');
  p.heldTicks = 2; p.record('attempt');
  expect(() => report(p.snapshot())).toThrow('Unresolved');
  p.counts.attempt = -1; expect(() => report(p.snapshot())).toThrow('Invalid');
});

it('groups cross-seed observations without hiding absent telemetry or pooling counters', () => {
  const absent = new TackleProbe(); absent.heldTicks = 20;
  const eligible = new TackleProbe(); eligible.heldTicks = 10; eligible.pressureTicks = 2;
  eligible.record('eligible'); eligible.record('commitWait');
  const rows = [{seed: 1, tackleFunnel: absent.snapshot()}, {seed: 2, tackleFunnel: eligible.snapshot()}, {seed: 3}];
  const before = JSON.stringify(rows);
  const summary = summariseTackleSeeds(rows);
  expect(summary.seedCount).toBe(3); expect(summary.availableSeeds).toBe(2);
  expect(summary.observations['missing telemetry']).toBe(1);
  expect(summary.observations['eligibility observed, no committed attempt']).toBe(1);
  expect(summary.seeds[0].observation).toContain('no defender within 5m');
  expect(summary).not.toHaveProperty('conversionRate');
  expect(JSON.stringify(rows)).toBe(before);
  expect(() => summariseTackleSeeds([])).toThrow('nonempty');
  expect(() => summariseTackleSeeds([rows[0], rows[0]])).toThrow('duplicate');
});

it('retains bounded decision history independently from protected/outcome tail', () => {
  const probe = new TackleProbe();
  for (let i = 0; i < 70; i++) probe.record('commitWait', 1, 2, 1.5, i / 60);
  for (let i = 0; i < 40; i++) probe.record('protected');
  const snapshot = probe.snapshot();
  expect(snapshot.decisions).toHaveLength(64);
  expect(snapshot.decisions[0].commitSeconds).toBe(6 / 60);
  expect(snapshot.decisions[63]).toMatchObject({tackler: 1, carrier: 2, distance: 1.5});
  snapshot.decisions[0].tackler = 99;
  expect(probe.snapshot().decisions[0].tackler).toBe(1);
  expect(probe.counts.commitWait).toBe(70);
});
it('bounds and copies tick-keyed commitment history independently of pair observations', () => {
  const p = new TackleProbe();
  for (let tick = 1; tick <= 140; tick++) {
    p.updateTick = tick; p.commitment('accumulate', 1, 2, tick / 60);
    p.record('outOfRange', 3, 2, 20);
  }
  const snapshot = p.snapshot();
  expect(snapshot.commitments).toHaveLength(128);
  expect(snapshot.commitments[0].tick).toBe(13);
  snapshot.commitments[0].seconds = 999;
  expect(p.snapshot().commitments[0].seconds).toBe(13 / 60);
});
