import { describe, expect, it } from 'vitest';
import { defendGoalX } from '../src/rules/field';
import { AFL_SETTINGS } from '../src/rules/types';
import { MatchSim, emptyHumanIntent } from '../src/sim/match';
import { TeamPlan, markingSpot } from '../src/sim/teamPlan';

/** The back line and the men it marks, over whole passages of play (#489). */
interface BackLine { goalSide: number; gap: number; swapsPerMinute: number; freeForwards: number }

function watch(seed: number, seconds: number): BackLine {
  const sim = new MatchSim({ ...AFL_SETTINGS, seed, quarterSeconds: 300 }, 'afl', 0);
  sim.attract = true;
  sim.start();
  let marking = 0; let goalSide = 0; let gap = 0; let swaps = 0; let forwards = 0; let free = 0;
  let had = new Map<number, number>();
  for (let tick = 0; tick < seconds * 60; tick++) {
    sim.update(1 / 60, emptyHumanIntent());
    if (tick % 15 !== 0 || sim.state.phase !== 'live') continue;
    const { players, ball } = sim.state;
    const by = new Map(players.map((p) => [p.id, p]));
    const jobs = (sim as unknown as { teamPlan: TeamPlan }).teamPlan.jobs;
    const has = new Map<number, number>();
    for (const [id, job] of jobs) {
      if (job.kind !== 'mark') continue;
      const me = by.get(id)!;
      const man = by.get(job.targetId!)!;
      const towardsGoal = defendGoalX(me.team, 1) > man.x ? 1 : -1;
      marking++;
      if ((me.x - man.x) * towardsGoal >= -2) goalSide++;
      gap += Math.hypot(me.x - man.x, me.z - man.z);
      if (had.has(id) && had.get(id) !== man.id) swaps++;
      has.set(id, man.id);
    }
    had = has;
    const carrier = ball.mode === 'held' ? by.get(ball.holderId!) : undefined;
    if (!carrier) continue;
    const goal = defendGoalX(carrier.team === 0 ? 1 : 0, 1);
    for (const f of players) {
      if (f.onBench || f.team !== carrier.team || f.id === carrier.id || Math.abs(f.x - goal) > 50) continue;
      forwards++;
      if (!players.some((q) => q.team !== f.team && !q.onBench && Math.hypot(q.x - f.x, q.z - f.z) < 8)) free++;
    }
  }
  return { goalSide: goalSide / marking, gap: gap / marking, swapsPerMinute: swaps / (marking / 4 / 60), freeForwards: free / forwards };
}

describe('the back line (#489)', () => {
  // Before, over ten matches: 71% goal-side, 7.6 m off, 7.4 swaps a minute, 27% of forwards free.
  it.each([1, 7, 42])('gets between its men and the goal and stays with them, seed %i', (seed) => {
    const seen = watch(seed, 240);
    expect(seen.goalSide).toBeGreaterThan(0.8);
    expect(seen.gap).toBeLessThan(6);
    expect(seen.swapsPerMinute).toBeLessThan(1);
  });

  it('leaves no more than one forward in four free near goal', () => {
    const seen = [1, 7, 42].map((seed) => watch(seed, 240).freeForwards);
    expect(seen.reduce((a, b) => a + b, 0) / seen.length).toBeLessThan(0.25);
  });

  const start = () => {
    const sim = new MatchSim({ ...AFL_SETTINGS, seed: 42 }, 'afl', 0);
    sim.start();
    sim.state.phase = 'live';
    return sim;
  };

  it('marks from the goal side at both ends', () => {
    const { state } = start();
    for (const p of state.players.filter((q) => !q.onBench)) {
      const goal = defendGoalX(p.team === 0 ? 1 : 0, 1);
      if (Math.abs(p.x - goal) < 4) continue;
      const spot = markingSpot(p, 'afl', 1);
      expect(Math.hypot(spot.x - goal, spot.z)).toBeLessThan(Math.hypot(p.x - goal, p.z));
    }
  });

  it('keeps the same men when the ball comes loose, and never two on one', () => {
    const sim = start();
    const plan = new TeamPlan();
    sim.engine.giveBallTo(sim.state.players.find((p) => p.team === 1 && p.role === 'midfielder')!.id);
    const marks = () => new Map([...plan.update(sim.state, 1, 'afl')]
      .filter(([, j]) => j.kind === 'mark').map(([id, j]) => [id, j.targetId]));
    const held = marks();
    expect(held.size).toBeGreaterThanOrEqual(5);
    expect(new Set(held.values()).size).toBe(held.size);
    Object.assign(sim.state.ball, { mode: 'loose', holderId: null, y: 0.2, vx: 0, vy: 0, vz: 0, bounced: true });
    const loose = marks();
    expect(loose.size).toBeGreaterThanOrEqual(3);
    for (const [id, man] of loose) if (held.has(id)) expect(man).toBe(held.get(id));
  });
});
