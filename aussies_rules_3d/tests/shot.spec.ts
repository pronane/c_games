import { describe, expect, it } from 'vitest';
import { RulesEngine } from '../src/rules/engine';
import { AFL_SETTINGS, FIELD } from '../src/rules/types';
import { MatchSim, emptyHumanIntent } from '../src/sim/match';
import { goalChance, goalWindow, kickSpread } from '../src/sim/shot';

const player = () => {
  const sim = new MatchSim({ ...AFL_SETTINGS, seed: 1 }, 'afl', 0);
  sim.start();
  const p = sim.state.players[0];
  p.stats.kicking = 0.75;
  return p;
};

describe('shots at goal (#1053)', () => {
  const set = { setShot: true, pressured: false };
  const chance = (metres: number, z: number, opts = set) =>
    goalChance(goalWindow(FIELD.goalLineX - metres, z, 0, 1).half, kickSpread(player(), 'afl', opts));

  it('gets harder with distance, angle and pressure', () => {
    expect(chance(20, 0)).toBeGreaterThan(chance(35, 0));
    expect(chance(35, 0)).toBeGreaterThan(chance(50, 0));
    expect(chance(20, 0)).toBeGreaterThan(chance(20, 25));
    const open = { setShot: false, pressured: false };
    const pressed = { setShot: false, pressured: true };
    expect(chance(30, 0)).toBeGreaterThan(chance(30, 0, open));
    expect(chance(30, 0, open)).toBeGreaterThan(chance(30, 0, pressed));
  });

  it('matches the documented set-shot chances for an average kicker', () => {
    expect(chance(30, 0)).toBeCloseTo(0.7, 1);
    expect(chance(50, 0)).toBeCloseTo(0.47, 1);
  });

  it('looks the same from both ends', () => {
    const a = goalWindow(40, 12, 0, 1);
    const b = goalWindow(-40, -12, 1, 1);
    expect(b.half).toBeCloseTo(a.half, 12);
    expect(b.dirX).toBeCloseTo(-a.dirX, 12);
    expect(b.dirZ).toBeCloseTo(-a.dirZ, 12);
  });
});

describe('a behind post is never a dead end', () => {
  it('a strike on the outside of the post stops play for a ruling', () => {
    const engine = new RulesEngine({ ...AFL_SETTINGS, seed: 1 });
    engine.buildTeams();
    engine.startMatch();
    engine.state.phase = 'live';
    engine.state.ball.mode = 'loose';
    engine.state.ball.lastDisposal = 'kick';
    engine.onGoalLineCrossed(FIELD.goalLineX, FIELD.behindPostHalf + 0.4, { postHit: 'behindPost' });
    expect(engine.state.phase).toBe('freeKick');
  });

  it('a ball that scores nothing stays in play', () => {
    const engine = new RulesEngine({ ...AFL_SETTINGS, seed: 1 });
    engine.buildTeams();
    engine.startMatch();
    engine.state.phase = 'live';
    engine.state.ball.mode = 'loose';
    engine.onGoalLineCrossed(FIELD.goalLineX, FIELD.behindPostHalf + 1);
    expect(engine.state.ball.mode).toBe('loose');
  });

  it('live play never holds a dead ball', () => {
    // Seeds 5 and 15 froze until the siren before the fix.
    for (const seed of [5, 15]) {
      const sim = new MatchSim({ ...AFL_SETTINGS, difficulty: 'afl', seed }, 'afl', 0);
      sim.attract = true;
      sim.start();
      let dead = 0;
      for (let tick = 0; tick < 18000; tick++) {
        sim.update(1 / 60, emptyHumanIntent());
        dead = sim.state.phase === 'live' && sim.state.ball.mode === 'dead' ? dead + 1 : 0;
        expect(dead).toBeLessThan(2);
      }
    }
  }, 60_000);
});
