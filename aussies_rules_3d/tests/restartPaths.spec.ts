import { describe, expect, it } from 'vitest';
import { attackGoalX, defendGoalX, isOutOfBounds } from '../src/rules/field';
import { makeFreeKick } from '../src/rules/laws';
import { AFL_SETTINGS, FIELD, totalPoints, type MatchEvent, type PlayPhase, type Ends, type TeamId } from '../src/rules/types';
import { MatchSim, emptyHumanIntent } from '../src/sim/match';

/**
 * Every way play stops, followed until it is back in open play (#497). Each runs in the whole
 * match, both sides on AI, at both ends and on both sides of the ground.
 */
const TICK = 1 / 60;
const other = (t: TeamId): TeamId => (t === 0 ? 1 : 0);

function live(seed: number, settings = {}, ends: Ends = 1): MatchSim {
  const sim = new MatchSim({ ...AFL_SETTINGS, seed, ...settings }, 'afl', 0);
  sim.attract = true;
  sim.start();
  for (let i = 0; i < 900 && (sim.state.phase !== 'live' || sim.ruck.on); i++) sim.update(TICK, emptyHumanIntent());
  if (ends < 0) { // the second quarter: they have changed ends
    sim.state.clock.secondsRemaining = 0;
    for (let i = 0; i < 60 * 60 && !(sim.state.clock.quarter === 2 && sim.state.phase === 'live' && !sim.ruck.on); i++) sim.update(TICK, emptyHumanIntent());
  }
  expect(sim.state.phase).toBe('live');
  expect(sim.state.ends).toBe(ends);
  return sim;
}

/** Put the ball on its way over a line, as a kick by `team` from 30 m back. */
function send(sim: MatchSim, team: TeamId, x: number, z: number, vx: number, vz: number, over = {}): void {
  const kicker = sim.state.players.find((p) => p.team === team && !p.onBench)!;
  Object.assign(sim.state.ball, {
    x, z, y: 3, vx, vz, vy: 0, mode: 'loose', holderId: null, lastDisposal: 'kick', kickedById: kicker.id,
    handballedById: null, kickedFromX: x - Math.sign(vx) * 30, kickedFromZ: z - Math.sign(vz) * 30,
    kickDistance: 30, touched: false, bounced: false, ...over,
  });
}

/** Whether the man who last disposed of it had an opponent on him. */
const hurried = (sim: MatchSim, yes: boolean) => { (sim as unknown as { disposedUnderPressure: boolean }).disposedUnderPressure = yes; };

interface Followed { events: MatchEvent[]; phases: PlayPhase[]; seconds: number }

/** Run on until the restart is over, holding the match to its rules on every tick. */
function follow(sim: MatchSim, limit = 16): Followed {
  const events: MatchEvent[] = [];
  const phases: PlayPhase[] = [];
  for (let i = 0; i < limit * 60; i++) {
    const before = sim.state.phase;
    const now = sim.update(TICK, emptyHumanIntent());
    events.push(...now);
    const s = sim.state;
    if (phases[phases.length - 1] !== s.phase && (phases.length || s.phase !== 'live')) phases.push(s.phase);
    for (const t of [0, 1]) expect(s.players.filter((p) => p.team === t && !p.onBench)).toHaveLength(18);
    if (before !== 'live' && s.phase !== 'live') {
      expect(now.some((e) => e.type === 'tackle'), `tackled during ${s.phase}`).toBe(false);
      expect((sim as unknown as { cpuTackleTimer: number }).cpuTackleTimer).toBe(0);
    }
    if (s.phase === 'freeKick' || s.phase === 'kickIn') {
      const fk = s.freeKick!;
      const taker = s.players.find((p) => p.id === fk.takerId)!;
      expect(taker.team).toBe(fk.team);
      expect(taker.onBench).toBe(false);
      expect(s.ball.holderId).toBe(taker.id);
    }
    if (s.phase === 'live' && phases.length && !sim.ruck.on) return { events, phases, seconds: (i + 1) / 60 };
  }
  throw new Error(`still ${sim.state.phase} after ${limit} s: ${phases.join(' > ')}`);
}

for (const ends of [1, -1] as Ends[]) for (const team of [0, 1] as TeamId[]) {
  const inQuarter = (seed: number, settings = {}) => live(seed, settings, ends);
  const side = Math.sign(attackGoalX(team, ends));
  const line = side * (FIELD.goalLineX - 0.4);
  const at = (sim: MatchSim, t: TeamId) => [sim.state.scores[t].goals, sim.state.scores[t].behinds];

  describe(`${ends > 0 ? 'first' : 'second'} quarter, team ${team} attacking the ${side > 0 ? 'east' : 'west'} goal`, () => {
    it('goal: six points, then a centre ball-up', () => {
      const sim = inQuarter(11 + team);
      const was = at(sim, team);
      send(sim, team, line, 0, side * 20, 0);
      const { phases, events } = follow(sim);
      expect(at(sim, team)).toEqual([was[0] + 1, was[1]]);
      expect(phases).toEqual(['scoreCelebration', 'centreBallUp', 'live']);
      const goal = events.find((e) => e.type === 'goal')!;
      expect(sim.state.players.find((p) => p.id === goal.playerId)!.team).toBe(team); // it names the man who kicked it
    });

    it.each([
      ['between the outer posts', 6.4, {}],
      ['touched on the way through the goals', 0, { touched: true }],
      ['handballed through the goals', 1, { lastDisposal: 'handball' }],
      ['off a goal post', FIELD.goalPostHalf, {}],
    ])('behind, %s: one point, then a kick-in by the defence', (_what, z, over) => {
      const sim = inQuarter(21 + team);
      const was = at(sim, team);
      send(sim, team, line, z as number, side * 20, 0, over as object);
      const { phases, events } = follow(sim);
      expect(at(sim, team)).toEqual([was[0], was[1] + 1]);
      expect(phases.slice(0, 2)).toEqual(['scoreCelebration', 'kickIn']);
      const kickIn = events.find((e) => e.type === 'kickIn')!;
      expect(kickIn.team).toBe(other(team));
      expect(Math.abs(kickIn.x! - defendGoalX(other(team), ends))).toBeLessThan(FIELD.goalSquareDepth);
    });

    it('a defender kicking it through his own goals concedes a behind, not a goal', () => {
      const sim = inQuarter(31 + team);
      const was = at(sim, team);
      const theirs = totalPoints(sim.state.scores[other(team)]);
      hurried(sim, true);
      send(sim, other(team), line, 0, side * 20, 0, { kickedFromX: line });
      expect(follow(sim).phases.slice(0, 2)).toEqual(['scoreCelebration', 'kickIn']);
      expect(at(sim, team)).toEqual([was[0], was[1] + 1]);
      expect(totalPoints(sim.state.scores[other(team)])).toBe(theirs);
    });

    it('rushing a behind with time to spare also gives away a free kick', () => {
      const run = (underPressure: boolean, from: number) => {
        const sim = inQuarter(31 + team);
        hurried(sim, underPressure);
        send(sim, other(team), line, 6, side * 20, 0, { lastDisposal: 'handball', kickedFromX: side * (FIELD.goalLineX - from) });
        for (let i = 0; i < 5; i++) sim.update(TICK, emptyHumanIntent());
        return sim.state;
      };
      expect(run(true, 5).phase).toBe('scoreCelebration');
      for (const s of [run(false, 5), run(true, 12)]) {
        expect(s.freeKick).toMatchObject({ team, reason: 'deliberateRushedBehind' });
      }
    });

    it('running it over the goal line is a behind', () => {
      const sim = inQuarter(41 + team);
      const was = at(sim, team);
      const man = sim.state.players.find((p) => p.team === team && p.role === 'fullForward')!;
      Object.assign(man, { x: side * (FIELD.goalLineX - 0.6), z: 1, vx: side * 7, vz: 0, facing: side > 0 ? 0 : Math.PI });
      for (const p of sim.state.players) if (p !== man && Math.hypot(p.x - man.x, p.z - man.z) < 8) p.z += 15;
      sim.engine.onKick(man.id); // an earlier kick must not turn it into a goal
      sim.engine.giveBallTo(man.id);
      for (let i = 0; i < 30 && sim.state.phase === 'live'; i++) {
        Object.assign(man, { vx: side * 7, vz: 0, disposalWindup: null });
        sim.update(TICK, emptyHumanIntent());
      }
      expect(sim.state.phase).toBe('scoreCelebration');
      expect(at(sim, team)).toEqual([was[0], was[1] + 1]);
    });

    it('a behind post on the full is a free kick to the defence, after a bounce a throw-in', () => {
      const full = inQuarter(51 + team);
      send(full, team, line, FIELD.behindPostHalf, side * 20, 0);
      const a = follow(full);
      expect(a.phases[0]).toBe('freeKick');
      expect(a.events.find((e) => e.type === 'freeKick')!.team).toBe(other(team));
      const bounced = inQuarter(51 + team);
      send(bounced, team, line, FIELD.behindPostHalf, side * 20, 0, { bounced: true, y: 0.6 });
      expect(follow(bounced).phases[0]).toBe('throwIn');
    });

    it.each([1, -1])('out of bounds on wing %i: on the full, last disposal and off a hand', (wing) => {
      const x = side * 20;
      const z = wing * 70.5;
      const run = (over: object) => {
        const sim = inQuarter(61 + team);
        send(sim, team, x, z, side * 2, wing * 22, over);
        return { sim, ...follow(sim) };
      };
      const onFull = run({});
      expect(onFull.events.find((e) => e.type === 'freeKick')).toMatchObject({ team: other(team), text: 'outOnTheFull' });
      const rolled = run({ bounced: true, y: 0.4 });
      expect(rolled.events.find((e) => e.type === 'freeKick')).toMatchObject({ team: other(team), text: 'lastDisposalOOB' });
      const touched = run({ touched: true });
      expect(touched.phases[0]).toBe('throwIn');
      const thrown = touched.events.find((e) => e.type === 'throwIn')!;
      expect(isOutOfBounds(thrown.x!, thrown.z!)).toBe(false);
      expect(Math.sign(thrown.z!)).toBe(wing);
    });

    it.each(['mark', 'holdingTheBall'] as const)('a %s is taken by the man who earned it, near and far from goal', (reason) => {
      for (const x of [side * 40, 0, -side * 45]) {
        const sim = inQuarter(71 + team);
        const man = sim.state.players.find((p) => p.team === team && p.role === 'midfielder' && !p.down)!;
        sim.engine.awardFreeKick(makeFreeKick(team, man.id, x, 12, reason, { isMark: reason === 'mark' }));
        expect(sim.state.freeKick!.isSetShot).toBe(x === side * 40);
        expect(follow(sim).phases[0]).toBe('freeKick');
      }
    });

    it('a 50 m penalty moves him up the ground, and only one is announced', () => {
      const sim = inQuarter(81 + team);
      const man = sim.state.players.find((p) => p.team === team && p.role === 'midfielder' && !p.down)!;
      sim.engine.awardFreeKick(makeFreeKick(team, man.id, -side * 40, 0, 'mark', { isMark: true }));
      sim.engine.onProtectedAreaBreach(sim.state.players.find((p) => p.team !== team && !p.onBench)!.id);
      expect(sim.state.freeKick!.x).toBeCloseTo(side * 10, 3);
      expect(follow(sim).events.filter((e) => e.type === 'fiftyMetres')).toHaveLength(1);
    });
  });
}

describe('ball-ups', () => {
  it.each([[0, 0], [50, 30], [-50, -30], [20, -68]])('at %i, %i: thrown up, contested, and back in play', (x, z) => {
    const sim = live(91);
    sim.engine.startBallUp(x, z);
    const { phases, seconds } = follow(sim);
    expect(phases).toEqual(['ballUp', 'live']);
    expect(seconds).toBeLessThan(6);
  });
});

describe('the siren (Law 16.5)', () => {
  const nearTime = (seed: number) => {
    const sim = live(seed, { quarterSeconds: 60 });
    sim.state.clock.secondsRemaining = 0.05;
    return sim;
  };
  const toBreak = (sim: MatchSim) => {
    const events: MatchEvent[] = [];
    for (let i = 0; i < 15 * 60 && sim.state.phase !== 'quarterBreak'; i++) events.push(...sim.update(TICK, emptyHumanIntent()));
    expect(sim.state.phase).toBe('quarterBreak');
    expect(sim.state.clock.siren).toBe(false);
    return events;
  };

  it('a kick already in the air still counts', () => {
    const sim = nearTime(5);
    send(sim, 0, FIELD.goalLineX - 12, 0, 22, 0, { vy: 5 });
    const events = toBreak(sim);
    expect(events.filter((e) => e.type === 'goal')).toHaveLength(1);
    expect(events.filter((e) => e.type === 'siren' && e.text === 'quarter')).toHaveLength(1);
    expect(sim.state.scores[0].goals).toBe(1);
  });

  it('a mark in range before the siren is still kicked, whatever the angle', () => {
    for (const team of [0, 1] as TeamId[]) {
      const sim = nearTime(6);
      const man = sim.state.players.find((p) => p.team === team && p.role === 'keyForward')!;
      sim.engine.awardFreeKick(makeFreeKick(team, man.id, attackGoalX(team, 1) - Math.sign(attackGoalX(team, 1)) * 45, 40, 'mark', { isMark: true }));
      const events = toBreak(sim);
      expect(events.some((e) => e.type === 'stat' && e.text === 'kick' && e.playerId === man.id)).toBe(true);
    }
  });

  it('a mark taken after the siren is too late', () => {
    const sim = nearTime(7);
    send(sim, 0, 0, 0, 14, 0, { y: 4, vy: 4 });
    sim.update(TICK, emptyHumanIntent());
    sim.update(TICK, emptyHumanIntent());
    sim.update(TICK, emptyHumanIntent());
    sim.update(TICK, emptyHumanIntent());
    expect(sim.state.clock.siren).toBe(true);
    const man = sim.state.players.find((p) => p.team === 0 && !p.onBench)!;
    Object.assign(sim.state.ball, { kickDistance: 30, bounced: false, touched: false });
    sim.engine.onBallCaught(man.id);
    sim.update(TICK, emptyHumanIntent());
    expect(sim.state.phase).toBe('quarterBreak');
  });

  it('with the ball in open play it ends the quarter at once', () => {
    const sim = nearTime(8);
    sim.engine.giveBallTo(sim.state.players.find((p) => p.team === 0 && !p.onBench)!.id);
    for (let i = 0; i < 5; i++) sim.update(TICK, emptyHumanIntent());
    expect(sim.state.phase).toBe('quarterBreak');
  });
});
