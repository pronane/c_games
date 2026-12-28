import { describe, expect, it } from 'vitest';
import { attackGoalX } from '../src/rules/field';
import { makeFreeKick } from '../src/rules/laws';
import { AFL_SETTINGS, FIELD, type FreeKick, type MatchState } from '../src/rules/types';
import { celebrationShot } from '../src/render/camera';
import { celebrationClip } from '../src/render/players';
import { ReplayBuffer, ReplayDirector } from '../src/render/replayBuffer';
import { inHuddle } from '../src/sim/celebration';
import { MatchSim, emptyHumanIntent, type HumanIntent } from '../src/sim/match';
import { RUN_UP_METRES } from '../src/sim/setShot';

const TICK = 1 / 60;
const run = (sim: MatchSim, ticks: number, human: Partial<HumanIntent> = {}) => {
  for (let i = 0; i < ticks; i++) sim.update(TICK, { ...emptyHumanIntent(), ...human });
};

function match(attract = true): MatchSim {
  const sim = new MatchSim({ ...AFL_SETTINGS, seed: 4 }, 'afl', 0);
  sim.attract = attract;
  sim.start();
  for (let i = 0; i < 900 && (sim.state.phase !== 'live' || sim.ruck.on); i++) run(sim, 1);
  return sim;
}

function kickGoal(sim: MatchSim): MatchState {
  const kicker = sim.state.players.find((p) => p.team === 0 && p.role === 'keyForward')!;
  Object.assign(kicker, { x: 42, z: 8 });
  let k = 0; // some of his side up there with him, as there would be
  for (const p of sim.state.players) if (p.team === 0 && p !== kicker && ['halfForward', 'keyForward', 'fullForward'].includes(p.role)) Object.assign(p, { x: 34 + k * 5, z: 22 - k++ * 9 });
  Object.assign(sim.state.ball, {
    x: FIELD.goalLineX - 0.4, y: 3, z: 0, vx: 20, vy: 0, vz: 0, mode: 'loose', holderId: null, lastDisposal: 'kick',
    kickedById: kicker.id, handballedById: null, kickedFromX: 42, kickedFromZ: 8, kickDistance: 28, touched: false, bounced: false,
  });
  for (let i = 0; i < 10 && !sim.state.celebration; i++) run(sim, 1);
  expect(sim.state.celebration?.scorerId).toBe(kicker.id);
  return sim.state;
}

describe('a goal is celebrated', () => {
  it('team-mates get to the kicker, beaten men stand, and the clock waits', () => {
    const sim = match();
    const s = kickGoal(sim);
    const c = s.celebration!;
    const clock = s.clock.secondsRemaining;
    let most = 0;
    let closest = 9;
    for (let i = 0; i < 230 && s.phase === 'scoreCelebration'; i++) {
      run(sim, 1);
      const group = s.players.filter((p) => s.celebration && inHuddle(p, s, s.celebration));
      most = Math.max(most, group.length);
      if (group.length > 2) for (const a of group) for (const b of group) if (a !== b) closest = Math.min(closest, Math.hypot(a.x - b.x, a.z - b.z));
      for (const p of s.players) if (!p.onBench) expect(Number.isFinite(p.x + p.z)).toBe(true);
    }
    expect(c.mates.length).toBeGreaterThanOrEqual(3);
    expect(most).toBeGreaterThanOrEqual(4); // the kicker and at least three of them
    expect(closest).toBeGreaterThan(0.55); // round him, not inside him
    expect(s.clock.secondsRemaining).toBe(clock);
    run(sim, 120);
    expect(s.celebration ?? null).toBeNull();
    expect(['centreBallUp', 'live']).toContain(s.phase);
  });

  it('the player can cut it short', () => {
    const sim = match(false);
    const s = kickGoal(sim);
    run(sim, 70);
    sim.engine.cutCelebration();
    run(sim, 5);
    expect(s.phase).toBe('centreBallUp');
  });

  it('gives each of them a move, and only once they are there', () => {
    const sim = match();
    const s = kickGoal(sim);
    const kicker = s.players.find((p) => p.id === s.celebration!.scorerId)!;
    expect(celebrationClip(kicker, s, 0)).toBeNull(); // still running
    run(sim, 170);
    expect(celebrationClip(kicker, s, 0)).toBe('afl_goal_roar');
    const mates = s.players.filter((p) => s.celebration!.mates.includes(p.id) && inHuddle(p, s, s.celebration!));
    expect(new Set(mates.map((p) => celebrationClip(p, s, 0))).size).toBeGreaterThan(1); // not all the same
    const other = s.players.find((p) => p.team === 0 && !p.onBench && p !== kicker && !s.celebration!.mates.includes(p.id))!;
    expect(celebrationClip(other, s, 0)).toBeNull();
  });

  it('the camera goes to the kicker after the goal itself has been seen', () => {
    const sim = match();
    const s = kickGoal(sim);
    expect(celebrationShot(s)).toBeNull();
    run(sim, 60);
    const shot = celebrationShot(s)!;
    const kicker = s.players.find((p) => p.id === s.celebration!.scorerId)!;
    expect(Math.hypot(shot.pos.x - kicker.x, shot.pos.z - kicker.z)).toBeLessThan(10);
    expect(shot.at).toMatchObject({ x: kicker.x, z: kicker.z });
  });

  it('the replay after it still shows the goal, not the celebration', () => {
    const buffer = new ReplayBuffer(300);
    const sim = match();
    for (let i = 0; i < 200; i++) buffer.push(sim.state);
    const director = new ReplayDirector();
    director.queueAuto(3.6, 1);
    let shown = false;
    for (let i = 0; i < 230 && !shown; i++) {
      const state = { ...sim.state, clock: { ...sim.state.clock, secondsRemaining: i } };
      buffer.push(state as MatchState);
      shown = director.tickPending(TICK, buffer);
    }
    expect(shown).toBe(true);
    director.start(buffer, 3.5, 60);
    let last = director.step(TICK);
    for (let i = 0; i < 900 && last && !last.finished; i++) last = director.step(TICK);
    expect(last!.frame.secondsRemaining).toBeGreaterThan(55); // the footage ends one second after it was asked for
    expect(last!.frame.secondsRemaining).toBeLessThan(65);
  });
});

describe('a set shot', () => {
  const award = (sim: MatchSim, team: 0 | 1, x: number, z: number): FreeKick => {
    const man = sim.state.players.find((p) => p.team === team && p.role === 'keyForward')!;
    sim.engine.awardFreeKick(makeFreeKick(team, man.id, x, z, 'mark', { isMark: true }));
    return sim.state.freeKick!;
  };

  it.each([[0, 40, 10], [1, -45, -5]] as const)('team %i: he goes back, runs in and kicks behind the mark, with a man standing it', (team, x, z) => {
    const sim = match();
    const fk = award(sim, team, x, z);
    const man = sim.state.players.find((p) => p.id === fk.takerId)!;
    const goalX = attackGoalX(team, 1);
    let furthest = 0;
    let onTheMark = 9;
    let pace = 0;
    let kicked = false;
    for (let i = 0; i < 8 * 60 && !kicked; i++) {
      furthest = Math.max(furthest, Math.hypot(man.x - x, man.z - z));
      pace = Math.hypot(man.vx, man.vz);
      for (const p of sim.state.players) if (p.team !== team && !p.onBench) onTheMark = Math.min(onTheMark, Math.hypot(p.x - x, p.z - z));
      kicked = sim.update(TICK, emptyHumanIntent()).some((e) => e.type === 'stat' && e.text === 'kick' && e.playerId === man.id);
    }
    expect(kicked).toBe(true);
    expect(furthest).toBeGreaterThan(RUN_UP_METRES - 1.5);
    expect(pace).toBeGreaterThan(3.5); // he runs through it
    expect(Math.hypot(goalX - man.x, man.z)).toBeGreaterThan(Math.hypot(goalX - x, z) - 0.5); // not over the mark
    expect(onTheMark).toBeLessThan(2.5);
    // He kicks over the man on the mark from a few metres back, not from on top of him.
    const nearest = Math.min(...sim.state.players.filter((p) => p.team !== team && !p.onBench).map((p) => Math.hypot(p.x - man.x, p.z - man.z)));
    expect(nearest).toBeGreaterThan(3);
  });

  it('the player walks back by himself, runs in while the kick is held, and never strays over the mark', () => {
    const sim = match(false);
    const fk = award(sim, 0, 42, 6);
    const man = sim.state.players.find((p) => p.id === fk.takerId)!;
    sim.pickControlled(true);
    run(sim, 200);
    const back = Math.hypot(man.x - fk.markX, man.z - fk.markZ);
    expect(back).toBeGreaterThan(RUN_UP_METRES - 1.5);
    run(sim, 300, { kickHeld: true });
    expect(sim.state.phase).toBe('freeKick');
    expect(Math.hypot(man.x - fk.markX, man.z - fk.markZ)).toBeLessThan(3.2);
    run(sim, 1, { kickReleased: true });
    // The leg is drawn back already, so the ball goes within a tenth of a second.
    expect(man.disposalWindup?.asked?.setShot).toBe(true);
    run(sim, 6);
    expect(sim.state.phase).toBe('live');
    expect(sim.state.ball.kickedById).toBe(man.id);
  });

  it('running off his line is playing on, but a stick still held from the mark is not', () => {
    const sim = match(false);
    award(sim, 0, 0, 0);
    sim.pickControlled(true);
    run(sim, 40, { moveZ: 1 });
    expect(sim.state.phase).toBe('freeKick');
    run(sim, 110, { moveZ: 1 });
    expect(sim.state.phase).toBe('live');
  });
});
