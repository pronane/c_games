import { describe, expect, it } from 'vitest';
import { attackGoalX, defendGoalX, insideAttackArc } from '../src/rules/field';
import { AFL_SETTINGS, FIELD, type MatchEvent } from '../src/rules/types';
import { MatchSim, emptyHumanIntent } from '../src/sim/match';

/** Law 12.1(d): the teams change ends at the end of each quarter. */
function match(seed: number, quarterSeconds: number): MatchSim {
  const sim = new MatchSim({ ...AFL_SETTINGS, seed, quarterSeconds }, 'afl', 0);
  sim.attract = true;
  sim.start();
  return sim;
}

describe('changing ends', () => {
  it('each quarter, and only then', () => {
    const sim = match(3, 40);
    const ends: Record<number, Set<number>> = {};
    for (let i = 0; i < 60 * 600 && sim.state.phase !== 'matchEnd'; i++) {
      sim.update(1 / 60, emptyHumanIntent());
      (ends[sim.state.clock.quarter] ??= new Set()).add(sim.state.ends);
    }
    expect(sim.state.phase).toBe('matchEnd');
    expect(Object.values(ends).map((e) => [...e])).toEqual([[1], [-1], [1], [-1]]);
  });

  it('lines the sides up the other way round for the second quarter', () => {
    const sim = match(4, 30);
    for (let i = 0; i < 60 * 200 && sim.state.clock.quarter < 2; i++) sim.update(1 / 60, emptyHumanIntent());
    const { players, ends } = sim.state;
    expect(ends).toBe(-1);
    for (const p of players.filter((q) => !q.onBench)) {
      if (p.role === 'fullForward' || p.role === 'keyForward' || p.role === 'halfForward') {
        expect(insideAttackArc(p.x, p.z, p.team, ends)).toBe(true);
      }
      if (p.role === 'fullback') expect(Math.abs(p.x - defendGoalX(p.team, ends))).toBeLessThan(8);
    }
  });

  it('goals go to the side kicking that way, in both halves of the match', () => {
    // Whole matches: every goal in open play is at the goal its side is attacking that quarter.
    let goals = 0;
    for (const seed of [5, 9]) {
      const sim = match(seed, 200);
      for (let i = 0; i < 60 * 1400 && sim.state.phase !== 'matchEnd'; i++) {
        const events: MatchEvent[] = sim.update(1 / 60, emptyHumanIntent());
        for (const e of events) {
          if (e.type !== 'goal') continue;
          goals++;
          expect(e.x).toBe(attackGoalX(e.team!, sim.state.ends));
        }
      }
      expect(sim.state.phase).toBe('matchEnd');
    }
    expect(goals).toBeGreaterThan(4);
    expect(attackGoalX(0, 1)).toBe(FIELD.goalLineX);
    expect(attackGoalX(0, -1)).toBe(-FIELD.goalLineX);
  });
});
