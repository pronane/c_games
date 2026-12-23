import { describe, expect, it } from 'vitest';
import { MatchSim, emptyHumanIntent } from '../src/sim/match';
import { AFL_SETTINGS } from '../src/rules/types';
import { kickSpread } from '../src/sim/shot';

describe('match pace, AI against AI', () => {
  it('keeps the ball in play and has carriers running', () => {
    let live = 0;
    let ticks = 0;
    let pace = 0;
    let carried = 0;
    let quickPlayOns = 0;
    for (const seed of [20261030, 7, 99]) {
      const sim = new MatchSim({ ...AFL_SETTINGS, seed, difficulty: 'afl' }, 'afl', 0);
      sim.attract = true;
      sim.start();
      for (let t = 0; t < 18000; t++) {
        const standing = sim.state.phase === 'freeKick';
        sim.update(1 / 60, emptyHumanIntent());
        const { phase, ball, players } = sim.state;
        ticks++;
        if (phase !== 'live') continue;
        live++;
        if (standing && ball.mode === 'held') quickPlayOns++;
        const carrier = ball.mode === 'held' ? players.find((p) => p.id === ball.holderId) : undefined;
        if (carrier) { pace += Math.hypot(carrier.vx, carrier.vz); carried++; }
      }
    }
    // Before: 72% live, 4.6 m/s, and nobody ever ran on from a mark.
    expect(live / ticks).toBeGreaterThan(0.75);
    expect(pace / carried).toBeGreaterThan(5.3);
    expect(quickPlayOns).toBeGreaterThan(5);
  }, 60_000);

  it('makes a kick at full pace harder to keep straight than one at a jog', () => {
    const at = (vx: number) => kickSpread({ vx, vz: 0, stats: { kicking: 0.7 } } as never, 'afl', { setShot: false, pressured: false });
    expect(at(8)).toBeGreaterThan(at(3) * 1.2);
    expect(at(0)).toBe(at(3));
  });
});
