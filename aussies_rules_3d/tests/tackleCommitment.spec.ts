import { it, expect } from 'vitest';
import { MatchSim, emptyHumanIntent } from '../src/sim/match';
import { AFL_SETTINGS } from '../src/rules/types';
import { setupPressureFixture } from '../src/sim/captureScenario';

function fixture() {
  const sim = new MatchSim({...AFL_SETTINGS, seed: 42}); sim.start();
  setupPressureFixture(sim, 'pressure-kick');
  const carrier = sim.controlled()!;
  const defenders = sim.state.players.filter(p => p.team !== carrier.team && !p.onBench);
  Object.assign(defenders[0], {x: 1.8, z: 0, vx: 0, vz: 0});
  sim.update(1 / 60, emptyHumanIntent());
  expect(sim.tackleProbe.snapshot().commitments.at(-1)?.reason).toBe('accumulate');
  return {sim, carrier, defenders};
}

it('records no-eligible reset on actual range loss and starts a fresh interval on return', () => {
  const {sim, carrier, defenders} = fixture();
  Object.assign(defenders[0], {x: 30, z: 0, vx: 0, vz: 0});
  sim.update(1 / 60, emptyHumanIntent());
  expect(sim.tackleProbe.snapshot().commitments.at(-1)).toMatchObject({tick: 2, reason: 'noEligibleCpu', seconds: 1 / 60});
  Object.assign(defenders[0], {x: carrier.x + 1.8, z: carrier.z, vx: 0, vz: 0});
  sim.update(1 / 60, emptyHumanIntent());
  expect(sim.tackleProbe.snapshot().commitments.at(-1)).toMatchObject({tick: 3, reason: 'accumulate', seconds: 1 / 60});
  expect(sim.tackleProbe.counts.attempt).toBe(0);
});

it('records the old pair before resetting on defender replacement', () => {
  const {sim, carrier, defenders} = fixture();
  Object.assign(defenders[0], {x: 30, z: 0, vx: 0, vz: 0});
  Object.assign(defenders[1], {x: carrier.x + 1.8, z: carrier.z, vx: 0, vz: 0});
  sim.update(1 / 60, emptyHumanIntent());
  expect(sim.tackleProbe.snapshot().commitments.slice(-2)).toEqual([
    {tick: 2, reason: 'pairChanged', tackler: defenders[0].id, carrier: carrier.id, seconds: 1 / 60},
    {tick: 2, reason: 'accumulate', tackler: defenders[1].id, carrier: carrier.id, seconds: 1 / 60},
  ]);
});

it('clears accumulated commitment during a protected restart without an attempt', () => {
  const {sim} = fixture();
  sim.state.phase = 'freeKick';
  sim.update(1 / 60, emptyHumanIntent());
  expect(sim.tackleProbe.snapshot().commitments.at(-1)).toMatchObject({tick: 2, reason: 'protected', seconds: 1 / 60});
  expect(sim.tackleProbe.counts.attempt).toBe(0);
});

it('distinguishes cooldown rejection from range loss before clearing CPU commitment', () => {
  const {sim, defenders} = fixture();
  defenders[0].tackleCooldown = 1;
  sim.update(1 / 60, emptyHumanIntent());
  expect(sim.tackleProbe.snapshot().commitments.at(-1)).toMatchObject({tick: 2, reason: 'noEligibleCpu', seconds: 1 / 60});
  expect(sim.tackleProbe.snapshot().decisions.some(row => row.stage === 'cooldown' && row.tackler === defenders[0].id)).toBe(true);
  expect(sim.tackleProbe.counts.attempt).toBe(0);
});

it('does not carry defender commitment across a change of carrier', () => {
  const {sim, carrier, defenders} = fixture();
  const replacement = sim.state.players.find(p => p.team === carrier.team && p.id !== carrier.id && !p.onBench)!;
  Object.assign(replacement, {x: carrier.x, z: carrier.z, vx: 0, vz: 0});
  Object.assign(carrier, {x: -30, z: -20, vx: 0, vz: 0});
  sim.engine.giveBallTo(replacement.id);
  sim.update(1 / 60, emptyHumanIntent());
  expect(sim.tackleProbe.snapshot().commitments.slice(-2)).toEqual([
    {tick: 2, reason: 'pairChanged', tackler: defenders[0].id, carrier: carrier.id, seconds: 1 / 60},
    {tick: 2, reason: 'accumulate', tackler: defenders[0].id, carrier: replacement.id, seconds: 1 / 60},
  ]);
  expect(sim.tackleProbe.counts.attempt).toBe(0);
});
