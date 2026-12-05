import { it, expect } from 'vitest';
import { MatchSim, emptyHumanIntent } from '../src/sim/match';
import { AFL_SETTINGS } from '../src/rules/types';

// Isolated state probes, not contact-animation or long-flight acceptance.
function probe(height: number, speed: number, distance: number) {
  const sim = new MatchSim({...AFL_SETTINGS, seed: 42}); sim.start();
  sim.state.phase = 'live'; sim.state.freeKick = null;
  const player = sim.controlled()!;
  for (const p of sim.state.players) Object.assign(p, {x: -60, z: 50, vx: 0, vz: 0});
  Object.assign(player, {x: distance, z: 0});
  Object.assign(sim.state.ball, {mode: 'loose', holderId: null, x: 0, y: height, z: 0,
    vx: speed, vz: 0, vy: 0});
  sim.engine.drainEvents();
  const events = sim.update(1 / 60, emptyHumanIntent());
  return {holder: sim.state.ball.holderId, player: player.id, events};
}

it('does not grant possession above reach, in the intermediate height gap, or outside catch range', () => {
  for (const [height, speed, distance] of [[3.5, 0, 0], [1.5, 0, 0], [2.2, 0, 5], [0.4, 15, 0]]) {
    const result = probe(height, speed, distance);
    expect(result.holder, `height=${height},speed=${speed},distance=${distance}`).toBeNull();
    expect(result.events.some(e => e.type === 'mark')).toBe(false);
  }
});
it('positive controls acquire a reachable overhead or low slow ball', () => {
  for (const height of [0.4, 2.2]) {
    const result = probe(height, 0, 0);
    expect(result.holder).toBe(result.player);
  }
});
