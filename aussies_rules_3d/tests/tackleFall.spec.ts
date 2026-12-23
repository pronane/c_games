import { describe, expect, it } from 'vitest';
import { AFL_SETTINGS } from '../src/rules/types';
import { MatchSim, emptyHumanIntent } from '../src/sim/match';
import { CARRIER_DOWN_S, TACKLER_DOWN_S, TackleFalls, fallsBackwards } from '../src/sim/tackleFall';

const DT = 1 / 60;

/** Two men in open play, everyone else at the far end. */
function pair(facing = 0) {
  const sim = new MatchSim({ ...AFL_SETTINGS, seed: 3 });
  sim.attract = true;
  sim.start();
  const on = sim.state.players.filter((p) => !p.onBench);
  on.forEach((p, i) => Object.assign(p, { x: -60 + (i % 9) * 3, z: -40 + Math.floor(i / 9) * 3, vx: 0, vz: 0 }));
  const carrier = on.find((p) => p.team === 0)!;
  const tackler = on.find((p) => p.team === 1)!;
  Object.assign(carrier, { x: 20, z: 10, vx: 6, vz: 0, facing });
  Object.assign(tackler, { x: 18.3, z: 10, vx: 6, vz: 0, facing: 0 });
  sim.state.phase = 'live';
  sim.engine.giveBallTo(carrier.id);
  return { sim, carrier, tackler, commit: () => (sim as unknown as { commitTackle(a: unknown, b: unknown): void }).commitTackle(tackler, carrier) };
}

describe('what a tackle does to the two men', () => {
  it('closes to a grip, takes them both out of the play and lets them up again', () => {
    const { sim, carrier, tackler, commit } = pair();
    commit();
    expect(carrier.down && tackler.down).toBe(true);
    let closest = 9;
    let last = { x: carrier.x, z: carrier.z };
    for (let t = 0; t < CARRIER_DOWN_S - 0.05; t += DT) {
      sim.update(DT, emptyHumanIntent());
      closest = Math.min(closest, Math.hypot(carrier.x - tackler.x, carrier.z - tackler.z));
      expect(Math.hypot(carrier.x - last.x, carrier.z - last.z)).toBeLessThan(0.12); // no jumps
      last = { x: carrier.x, z: carrier.z };
      if (t > TACKLER_DOWN_S + 0.1) expect(tackler.down).toBe(false);
    }
    expect(closest).toBeLessThan(0.65);
    for (let i = 0; i < 12; i++) sim.update(DT, emptyHumanIntent());
    expect(carrier.down).toBe(false);
  });

  it('drops him forwards from behind and backwards from in front', () => {
    const { carrier, tackler } = pair(0);
    expect(fallsBackwards(tackler, carrier)).toBe(false);
    carrier.facing = Math.PI;
    expect(fallsBackwards(tackler, carrier)).toBe(true);
  });

  it('jolts the ball loose from a man caught disposing of it', () => {
    const { sim, carrier, commit } = pair();
    carrier.disposalWindup = { kind: 'kick', remaining: 0.1, duration: 0.28, aimX: 1, aimZ: 0, power: 0.5 };
    commit();
    expect(sim.state.phase).toBe('live');
    expect(sim.state.ball.mode).toBe('loose');
    expect(carrier.disposalWindup).toBeNull();
    expect(Math.hypot(sim.state.ball.x - carrier.x, sim.state.ball.z - carrier.z)).toBeLessThan(1);
    for (let i = 0; i < 60; i++) sim.update(DT, emptyHumanIntent());
    expect([carrier.id]).not.toContain(sim.state.ball.holderId); // not picked up from the ground he is lying on
  });

  it('keeps a locked-in ball with him until the umpire puts it up', () => {
    const { sim, carrier, commit } = pair();
    commit();
    expect(sim.state.phase).toBe('ballUp');
    for (let i = 0; i < 45; i++) sim.update(DT, emptyHumanIntent());
    const b = sim.state.ball;
    expect(b.y).toBeLessThan(0.9);
    expect(Math.hypot(b.x - carrier.x, b.z - carrier.z)).toBeLessThan(0.8);
    let y = b.y;
    while (sim.state.phase === 'ballUp') {
      sim.update(DT, emptyHumanIntent());
      if (sim.state.phase === 'ballUp') { expect(Math.abs(b.y - y)).toBeLessThan(0.15); y = b.y; }
    }
    expect(sim.state.phase).toBe('live');
  });

  it('pays holding the ball where the tackler made the tackle', () => {
    const { sim, tackler, commit } = pair();
    for (let i = 0; i < 40; i++) sim.engine.step(DT);
    const at = { x: tackler.x, z: tackler.z };
    commit();
    expect(sim.state.freeKick?.reason).toBe('holdingTheBall');
    expect(tackler).toMatchObject(at);
  });

  it('forgets a tackle when the players are reset', () => {
    const { carrier, tackler } = pair();
    const falls = new TackleFalls();
    falls.start(tackler, carrier);
    falls.clear();
    expect(carrier.down || tackler.down).toBe(false);
    expect(falls.separationCap(tackler.id, carrier.id, DT)).toBeNull();
  });
});
