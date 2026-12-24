import { describe, expect, it } from 'vitest';
import { AFL_SETTINGS } from '../src/rules/types';
import { attackGoalX, defendGoalX, insideAttackArc } from '../src/rules/field';
import { MatchSim, emptyHumanIntent } from '../src/sim/match';
import { captureIntent } from '../src/sim/captureScenario';
import { TeamPlan, measureSpacing } from '../src/sim/teamPlan';
import { bestKickTarget } from '../src/sim/ai';

describe('AI spacing, structure, and tactical flow (#676 / #693)', () => {
  it('places defenders, midfielders/ruck, and forwards in their true 6-6-6 zones at start', () => {
    const sim = new MatchSim({ ...AFL_SETTINGS, seed: 42 }, 'afl', 0);
    sim.start();
    for (const team of [0, 1] as const) {
      const players = sim.state.players.filter((p) => p.team === team && !p.onBench);
      const defs = players.filter((p) => ['fullback', 'keyDefender', 'halfBack'].includes(p.role));
      const mids = players.filter((p) => ['midfielder', 'ruck'].includes(p.role));
      const fwds = players.filter((p) => ['halfForward', 'keyForward', 'fullForward'].includes(p.role));
      expect(defs).toHaveLength(6);
      expect(mids).toHaveLength(6);
      expect(fwds).toHaveLength(6);
      const oppTeam = team === 0 ? 1 : 0;
      for (const d of defs) expect(insideAttackArc(d.x, d.z, oppTeam, 1)).toBe(true);
      for (const f of fwds) expect(insideAttackArc(f.x, f.z, team, 1)).toBe(true);
      for (const m of mids) {
        expect(insideAttackArc(m.x, m.z, team, 1)).toBe(false);
        expect(insideAttackArc(m.x, m.z, oppTeam, 1)).toBe(false);
      }
      const ruck = mids.find((p) => p.role === 'ruck')!;
      expect(Math.hypot(ruck.x, ruck.z)).toBeLessThan(8);
    }
  });

  for (const seed of [11, 42, 123, 0x5eed5eed]) {
    it(`maintains full-oval spread and avoids swarming across seed=${seed} (60s live play)`, () => {
      const sim = new MatchSim({ ...AFL_SETTINGS, seed, quarterSeconds: 180 }, 'afl', 0);
      sim.attract = true;
      sim.start();
      let maxWithin5m = 0;
      let sumWithin5m = 0;
      let sumWithin10m = 0;
      let sumNearest = 0;
      let samples = 0;
      let minLongSpread = Infinity;
      let minLatSpread = Infinity;

      for (let tick = 0; tick < 3600; tick++) {
        sim.update(1 / 60, tick % 2 === 0 ? emptyHumanIntent() : captureIntent(tick));
        if (tick % 30 === 0 && sim.state.phase === 'live') {
          const s = measureSpacing(sim.state);
          maxWithin5m = Math.max(maxWithin5m, s.playersWithin5mOfBall);
          sumWithin5m += s.playersWithin5mOfBall;
          sumWithin10m += s.playersWithin10mOfBall;
          sumNearest += s.meanNearestNeighbourMetres;
          minLongSpread = Math.min(minLongSpread, s.teamLongitudinalSpreadMetres[0], s.teamLongitudinalSpreadMetres[1]);
          minLatSpread = Math.min(minLatSpread, s.teamLateralSpreadMetres[0], s.teamLateralSpreadMetres[1]);
          samples++;
        }
      }

      expect(samples).toBeGreaterThan(40);
      expect(sumWithin5m / samples).toBeLessThan(3.0);
      expect(maxWithin5m).toBeLessThanOrEqual(6);
      expect(sumWithin10m / samples).toBeLessThan(5.0);
      expect(sumNearest / samples).toBeGreaterThan(4.8);
      // Previously collapsed to ~27.48 m; full-oval roles must maintain >= 80 m longitudinal & >= 40 m lateral spread.
      expect(minLongSpread).toBeGreaterThan(80);
      expect(minLatSpread).toBeGreaterThan(40);
      expect(sim.teamDiagnostics.meanUtility).toBeGreaterThan(0);
      expect(sim.teamDiagnostics.replans).toBeGreaterThan(10);
    });
  }

  it('transitions roles immediately on turnover and exposes utility scores', () => {
    const sim = new MatchSim({ ...AFL_SETTINGS, seed: 42 }, 'afl', 0);
    sim.start();
    sim.state.phase = 'live';
    const plan = new TeamPlan();

    const t0Mid = sim.state.players.find((p) => p.team === 0 && p.role === 'midfielder')!;
    sim.engine.giveBallTo(t0Mid.id);
    const jobsA = plan.update(sim.state, 1 / 60, 'afl');
    const t0JobsA = [...jobsA.entries()].filter(([id]) => sim.state.players.find((p) => p.id === id)!.team === 0);
    expect(t0JobsA.some(([, j]) => j.kind === 'short')).toBe(true);
    expect(t0JobsA.some(([, j]) => j.kind === 'outlet')).toBe(true);
    expect(t0JobsA.some(([, j]) => j.kind === 'lead')).toBe(true);
    for (const [, j] of jobsA) expect(j.utility).toBeDefined();

    // Turnover to team 1: team 0 switches immediately from attack to contest/mark/cover.
    const t1Mid = sim.state.players.find((p) => p.team === 1 && p.role === 'midfielder')!;
    sim.engine.giveBallTo(t1Mid.id);
    const jobsB = plan.update(sim.state, 1 / 60, 'afl');
    expect(jobsB).not.toBe(jobsA);
    expect(plan.diagnostics.turnovers).toBe(1);
    const t0JobsB = [...jobsB.entries()].filter(([id]) => sim.state.players.find((p) => p.id === id)!.team === 0);
    expect(t0JobsB.filter(([, j]) => j.kind === 'contest').length).toBeGreaterThanOrEqual(1);
    expect(t0JobsB.some(([, j]) => j.kind === 'cover' || j.kind === 'mark')).toBe(true);
    // Defenders must stay on the goal-side of defended goal rather than sprinting forward.
    const fb0 = sim.state.players.find((p) => p.team === 0 && p.role === 'fullback')!;
    const fbJob = jobsB.get(fb0.id)!;
    expect(Math.abs(fbJob.x - defendGoalX(0, 1))).toBeLessThan(Math.abs(attackGoalX(0, 1) - defendGoalX(0, 1)) * 0.5);
  });

  it('scales tactical behaviour (not just scalar speed/accuracy) across rookie, club, and afl tiers', () => {
    const sim = new MatchSim({ ...AFL_SETTINGS, seed: 42 }, 'afl', 0);
    sim.start();
    sim.state.phase = 'live';
    const carrier = sim.state.players.find((p) => p.team === 0 && p.role === 'midfielder')!;
    carrier.x = 0;
    carrier.z = 0;
    sim.engine.giveBallTo(carrier.id);

    const rookiePlan = new TeamPlan();
    const aflPlan = new TeamPlan();
    const rookieJobs = rookiePlan.update(sim.state, 1 / 60, 'rookie');
    const aflJobs = aflPlan.update(sim.state, 1 / 60, 'afl');

    const countKind = (jobs: Map<number, { kind: string }>, team: 0 | 1, kind: string) =>
      [...jobs.entries()].filter(([id, j]) => sim.state.players.find((p) => p.id === id)!.team === team && j.kind === kind).length;

    // Rookie sends 1 presser and 0 staggered forward leads; AFL sends 2 pressers and 2 forward leads.
    expect(countKind(rookieJobs, 1, 'contest')).toBe(1);
    expect(countKind(aflJobs, 1, 'contest')).toBe(2);
    expect(countKind(rookieJobs, 0, 'lead')).toBe(0);
    expect(countKind(aflJobs, 0, 'lead')).toBe(2);

    // AFL evaluates wide/backwards switch options when forward lanes are crowded; rookie only looks forward.
    for (const p of sim.state.players) {
      if (p.onBench || p.id === carrier.id) continue;
      if (p.team === 0) {
        p.x = p.id === 1 ? -10 : 25;
        p.z = p.id === 1 ? -28 : 0;
      } else {
        p.x = 26;
        p.z = 0;
      }
    }
    const switchTarget = bestKickTarget(carrier, {
      state: sim.state,
      jobs: aflJobs,
      difficulty: 'afl',
      possessingTeam: 0,
      carrierId: carrier.id,
      liveTime: 2,
      rng: () => 0.5,
    });
    expect(switchTarget?.player.id).toBe(1);
  });
});
