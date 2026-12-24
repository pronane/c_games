import { describe, expect, it } from 'vitest';
import { captureIntent } from '../src/sim/captureScenario';
import { AFL_SETTINGS, totalPoints, type MatchEvent } from '../src/rules/types';
import { MatchSim, emptyHumanIntent } from '../src/sim/match';

/** Whole matches, first ball-up to final siren, with short quarters (#506). */
const TICK = 1 / 60;
const QUARTER_S = 75;
/** Nothing should hold play up for longer than this: a set shot may take 30 seconds if a player does nothing. */
const STUCK_S = 32;

function playOut(seed: number, human: boolean) {
  const sim = new MatchSim({ ...AFL_SETTINGS, seed, quarterSeconds: QUARTER_S }, 'afl', 0);
  sim.attract = !human;
  sim.start();
  const count: Record<string, number> = {};
  const goals = [0, 0];
  const behinds = [0, 0];
  let inPhase = 0;
  let phase = '';
  let idle = 0; // live play with a ball nobody is moving or fetching
  let ticks = 0;
  for (; ticks < 60 * 60 * 20 && sim.state.phase !== 'matchEnd'; ticks++) {
    const events: MatchEvent[] = sim.update(TICK, human ? captureIntent(ticks) : emptyHumanIntent());
    const s = sim.state;
    for (const e of events) {
      const k = e.type === 'stat' ? e.text! : e.type === 'freeKick' && s.freeKick?.isMark ? 'markPaid' : e.type;
      count[k] = (count[k] ?? 0) + 1;
      if (e.type === 'goal') goals[e.team!]++;
      if (e.type === 'behind') behinds[e.team!]++;
    }
    inPhase = s.phase === phase ? inPhase + TICK : 0;
    phase = s.phase;
    if (phase !== 'live') expect(inPhase, `stuck in ${phase}`).toBeLessThan(STUCK_S);
    const b = s.ball;
    idle = phase === 'live' && b.mode === 'loose' && Math.hypot(b.vx, b.vz) < 0.5 ? idle + TICK : 0;
    expect(idle, 'nobody goes for the ball').toBeLessThan(8);
    if (ticks % 30 === 0) {
      expect(Number.isFinite(b.x + b.y + b.z)).toBe(true);
      for (const t of [0, 1]) expect(s.players.filter((p) => p.team === t && !p.onBench)).toHaveLength(18);
    }
  }
  return { sim, count, goals, behinds, ticks };
}

describe('a complete match', () => {
  it.each([[1, false], [2, false], [3, false], [4, true], [5, true]] as const)('seed %i, a player on the controls: %s', (seed, human) => {
    const { sim, count, goals, behinds } = playOut(seed, human);
    const s = sim.state;
    expect(s.phase).toBe('matchEnd');
    expect(s.clock.quarter).toBe(4);
    expect(count.quarterEnd).toBe(4);
    for (const t of [0, 1]) expect([s.scores[t].goals, s.scores[t].behinds]).toEqual([goals[t], behinds[t]]);
    const lead = totalPoints(s.scores[0]) - totalPoints(s.scores[1]);
    expect(s.winner).toBe(lead === 0 ? null : lead > 0 ? 0 : 1);
    for (const k of ['kick', 'handball', 'mark', 'tackle', 'bounce', 'hitout', 'centreBallUp']) expect(count[k] ?? 0, k).toBeGreaterThan(0);
    expect(goals[0] + goals[1] + behinds[0] + behinds[1]).toBeGreaterThan(0);
  }, 60_000);

  it('plays the same match again from the same seed', () => {
    const a = playOut(6, false);
    const b = playOut(6, false);
    expect(b.count).toEqual(a.count);
    expect(b.ticks).toBe(a.ticks);
  }, 60_000);
});
