import { it, expect } from 'vitest';
import { TackleProbe } from '../src/sim/tackleProbe';
import { summariseTackleFunnel as report } from '../tools/tackle_funnel.mjs';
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
