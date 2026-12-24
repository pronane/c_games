import { describe, expect, it } from 'vitest';
import { AFL_SETTINGS, type MatchEvent, type PlayerState } from '../src/rules/types';
import { MatchSim, emptyHumanIntent, type HumanIntent } from '../src/sim/match';

/** Pushing a tackler away with a straight arm (#1187), and what the law makes of it (1.1, 18.6). */
interface Scene { sim: MatchSim; carrier: PlayerState; tackler: PlayerState; events: MatchEvent[] }

function scene(opts: { human?: boolean; angle?: number; pace?: number; roll: number }): Scene {
  const sim = new MatchSim({ ...AFL_SETTINGS, seed: 3 }, 'afl', 0);
  sim.attract = !opts.human;
  sim.start();
  const on = sim.state.players.filter((p) => !p.onBench);
  on.forEach((p, i) => Object.assign(p, { x: -60 + (i % 9) * 3, z: -40 + Math.floor(i / 9) * 3, vx: 0, vz: 0 }));
  const carrier = on.find((p) => p.team === 0)!;
  const tackler = on.find((p) => p.team === 1)!;
  sim.state.phase = 'live';
  sim.engine.giveBallTo(carrier.id);
  sim.controlledId = opts.human ? carrier.id : -1;
  (sim as unknown as { rng: () => number }).rng = () => opts.roll;
  const angle = opts.angle ?? 0;
  const pace = opts.pace ?? 6;
  const s: Scene = { sim, carrier, tackler, events: [] };
  Object.assign(carrier, { x: 0, z: 0, facing: 0, vx: pace, vz: 0 });
  Object.assign(tackler, { x: Math.cos(angle) * 1.8, z: Math.sin(angle) * 1.8, vx: 0, vz: 0, tackleCooldown: 0 });
  return s;
}

/** Hold the tackler at his man until he commits, and stop at the tick it is settled. */
function run(s: Scene, angle: number, pace: number, input: (tick: number) => Partial<HumanIntent> = () => ({})): void {
  for (let i = 0; i < 24; i++) {
    const got = s.sim.update(1 / 60, { ...emptyHumanIntent(), moveX: 1, ...input(i) });
    s.events.push(...got);
    if (got.some((e) => e.type === 'tackle' || e.text === 'fendOff') || s.tackler.missedTackles) return;
    s.carrier.disposalWindup = null;
    Object.assign(s.carrier, { facing: 0, vx: pace, vz: 0 });
    Object.assign(s.tackler, { x: s.carrier.x + Math.cos(angle) * 1.8, z: s.carrier.z + Math.sin(angle) * 1.8, vx: 0, vz: 0 });
  }
}
const fends = (s: Scene) => s.events.filter((e) => e.type === 'stat' && e.text === 'fendOff').length;

describe('fend-offs', () => {
  it('a runner pushes off a man he can see, keeps the ball and most of his pace', () => {
    const s = scene({ roll: 0.05 });
    run(s, -0.5, 6);
    expect(fends(s)).toBe(1);
    expect(s.sim.state.ball.holderId).toBe(s.carrier.id);
    expect(s.sim.state.phase).toBe('live');
    expect(Math.hypot(s.carrier.vx, s.carrier.vz)).toBeGreaterThan(4.5);
    // Pushed away from him, and not straight back into another tackle.
    const dx = s.tackler.x - s.carrier.x;
    const dz = s.tackler.z - s.carrier.z;
    expect((s.tackler.vx - s.carrier.vx * 0.3) * dx + s.tackler.vz * dz).toBeGreaterThan(0);
    expect(s.tackler.tackleCooldown).toBeGreaterThan(0.5);
  });

  it('with the arm on that side', () => {
    for (const angle of [-0.6, 0.6]) { // +z is on his right when he runs along +x
      const s = scene({ roll: 0.05, angle });
      run(s, angle, 6);
      expect(fends(s)).toBe(1);
      expect(s.carrier.fendLeft).toBe(angle < 0);
    }
  });

  it.each([['from behind', Math.PI, 6], ['standing still', 0, 0]] as const)('not %s', (_what, angle, pace) => {
    const s = scene({ roll: 0.05, angle, pace });
    run(s, angle, pace);
    expect(fends(s)).toBe(0);
    expect(s.sim.state.ball.holderId).toBe(s.carrier.id); // the tackle still slid off
  });

  it('was his chance: the next tackle that sticks is holding the ball', () => {
    const s = scene({ roll: 0.05 });
    run(s, -0.5, 6);
    expect(s.sim.state.phase).toBe('live');
    s.sim.engine.onTackle(s.tackler.id, s.carrier.id, {
      priorOpportunity: false, highContact: false, backContact: false, incorrectDisposal: false,
      attemptedDisposal: false, ballSpilledFree: false,
    });
    expect(s.sim.state.freeKick?.reason).toBe('holdingTheBall');
    expect(s.sim.state.freeKick?.team).toBe(s.tackler.team);
  });

  it('the player brings one on with the tackle button, if he times it', () => {
    const tries = (press: (i: number) => boolean) => {
      const s = scene({ human: true, roll: 0.5 });
      run(s, 0.3, 6, (i) => ({ tackle: press(i) }));
      return fends(s);
    };
    expect(tries(() => false)).toBe(0);
    expect(tries((i) => i === 8)).toBe(1);
    // Pressed too early it has gone by the time he arrives.
    const early = scene({ human: true, roll: 0.5 });
    for (let i = 0; i < 30; i++) { // he is nowhere near yet
      Object.assign(early.tackler, { x: 30, z: 30 });
      early.sim.update(1 / 60, { ...emptyHumanIntent(), moveX: 1, tackle: i === 0 });
      early.carrier.disposalWindup = null;
    }
    Object.assign(early.tackler, { x: early.carrier.x + 1.7, z: early.carrier.z });
    run(early, 0.3, 6);
    expect(fends(early)).toBe(0);
  });
});
