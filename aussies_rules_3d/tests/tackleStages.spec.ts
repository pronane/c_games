import { describe, expect, it } from 'vitest';
import { makeFreeKick } from '../src/rules/laws';
import { AFL_SETTINGS, type PlayerState } from '../src/rules/types';
import { MatchSim, emptyHumanIntent } from '../src/sim/match';
import type { TackleStage } from '../src/sim/tackleProbe';

/**
 * Every stage of the way to a tackle, and every reason it stops short, reached through the public
 * match update (#486). One fixture for each.
 */
const TICK = 1 / 60;

interface Scene { sim: MatchSim; carrier: PlayerState; tackler: PlayerState }

function scene(human = false): Scene {
  const sim = new MatchSim({ ...AFL_SETTINGS, seed: 3 }, 'afl', 1);
  sim.attract = !human;
  sim.start();
  const on = sim.state.players.filter((p) => !p.onBench);
  on.forEach((p, i) => Object.assign(p, { x: -60 + (i % 9) * 3, z: -40 + Math.floor(i / 9) * 3, vx: 0, vz: 0 }));
  const carrier = on.find((p) => p.team === 0)!;
  const tackler = on.find((p) => p.team === 1)!;
  sim.state.phase = 'live';
  sim.engine.giveBallTo(carrier.id);
  return { sim, carrier, tackler };
}

/** Hold the two of them `apart` metres apart for a number of ticks. */
function hold({ sim, carrier, tackler }: Scene, apart: number, ticks: number, roll = 0.5, press = false): void {
  (sim as unknown as { rng: () => number }).rng = () => roll;
  for (let i = 0; i < ticks; i++) {
    if (sim.state.ball.holderId === carrier.id) carrier.disposalWindup = null;
    Object.assign(carrier, { x: 0, z: 0, vx: 0, vz: 0 });
    Object.assign(tackler, { x: apart, z: 0, vx: 0, vz: 0 });
    sim.update(TICK, { ...emptyHumanIntent(), tackle: press });
  }
}

const REACHED: Record<TackleStage, () => MatchSim> = {
  noCarrier: () => { const s = scene(); Object.assign(s.sim.state.ball, { mode: 'loose', holderId: null, x: 60, z: 40, y: 0.2 }); hold(s, 3, 1); return s.sim; },
  protected: () => { const s = scene(); s.sim.engine.awardFreeKick(makeFreeKick(0, s.carrier.id, 0, 0, 'mark', { isMark: true })); hold(s, 1.7, 1); return s.sim; },
  outOfRange: () => { const s = scene(); hold(s, 4, 1); return s.sim; },
  cooldown: () => { const s = scene(); s.tackler.tackleCooldown = 1; hold(s, 1.7, 1); return s.sim; },
  eligible: () => { const s = scene(); hold(s, 1.7, 1); return s.sim; },
  buttonNotPressed: () => { const s = scene(true); s.sim.controlledId = s.tackler.id; s.sim.holdControl = true; hold(s, 1.7, 1); return s.sim; },
  commitWait: () => { const s = scene(); hold(s, 1.7, 5); return s.sim; },
  attempt: () => { const s = scene(); hold(s, 1.7, 22); return s.sim; },
  miss: () => { const s = scene(); hold(s, 1.7, 22, 0.01); return s.sim; },
  contact: () => { const s = scene(); hold(s, 1.7, 22); return s.sim; },
};

describe('the way to a tackle', () => {
  it.each(Object.keys(REACHED) as TackleStage[])('%s', (stage) => {
    const counts = REACHED[stage]().tackleProbe.counts;
    expect(counts[stage]).toBeGreaterThan(0);
    // Whatever stops it short, nothing further along may be counted.
    const stopsAt: Partial<Record<TackleStage, TackleStage[]>> = {
      noCarrier: ['eligible', 'attempt'], protected: ['eligible', 'attempt'], outOfRange: ['eligible', 'attempt'],
      cooldown: ['eligible', 'attempt'], buttonNotPressed: ['commitWait', 'attempt'], commitWait: ['attempt'], miss: ['contact'], contact: ['miss'],
    };
    for (const later of stopsAt[stage] ?? []) expect(counts[later], later).toBe(0);
  });

  it('starts a fresh wait after a tackle that was completed', () => {
    const s = scene();
    hold(s, 1.7, 22);
    expect(s.sim.tackleProbe.snapshot().commitments.at(-1)?.reason).toBe('attempt');
    expect((s.sim as unknown as { cpuTackleTimer: number }).cpuTackleTimer).toBe(0);
  });

  it('the button makes the tackle for a player who is close enough', () => {
    const s = scene(true);
    s.sim.controlledId = s.tackler.id;
    s.sim.holdControl = true;
    hold(s, 1.9, 1, 0.5, true);
    expect(s.sim.tackleProbe.counts).toMatchObject({ attempt: 1, contact: 1 });
  });
});
