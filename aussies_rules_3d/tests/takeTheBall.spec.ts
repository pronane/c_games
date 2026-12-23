import { describe, expect, it } from 'vitest';
import { AFL_SETTINGS, type PlayerState } from '../src/rules/types';
import { MatchSim, emptyHumanIntent } from '../src/sim/match';

const DT = 1 / 60;

function openPlay() {
  const sim = new MatchSim({ ...AFL_SETTINGS, seed: 21 }, 'afl', 0);
  sim.start();
  const on = sim.state.players.filter((p) => !p.onBench);
  on.forEach((p, i) => Object.assign(p, { x: -70 + (i % 9) * 6, z: -45 + Math.floor(i / 9) * 6, vx: 0, vz: 0 }));
  sim.state.phase = 'live';
  sim.state.ball.mode = 'dead';
  sim.update(DT, emptyHumanIntent());
  sim.state.phase = 'live';
  return { sim, mine: on.filter((p) => p.team === 0), theirs: on.filter((p) => p.team === 1) };
}
const put = (p: PlayerState, x: number, z: number) => Object.assign(p, { x, z, vx: 0, vz: 0 });

describe('the player is where the ball is', () => {
  it('gives him the ball carrier the moment his side has it', () => {
    const { sim, mine } = openPlay();
    for (const man of [mine[4], mine[11]]) {
      put(man, 30, 20);
      sim.engine.giveBallTo(man.id);
      sim.update(DT, emptyHumanIntent());
      expect(sim.controlledId).toBe(man.id);
      put(man, -40, -30);
    }
  });

  it('gives him one defender when the other side has it, and does not flick between them', () => {
    const { sim, theirs } = openPlay();
    put(theirs[3], 20, 10);
    sim.engine.giveBallTo(theirs[3].id);
    sim.update(DT, emptyHumanIntent());
    const first = sim.switchCount;
    for (let i = 0; i < 50 && sim.state.ball.holderId === theirs[3].id; i++) sim.update(DT, emptyHumanIntent());
    expect(sim.switchCount - first).toBeLessThanOrEqual(1);
    expect(sim.controlled()!.team).toBe(0);
  });

  it('holds a defender he picked himself', () => {
    const { sim, theirs } = openPlay();
    put(theirs[3], 20, 10);
    sim.engine.giveBallTo(theirs[3].id);
    sim.update(DT, emptyHumanIntent());
    sim.update(DT, { ...emptyHumanIntent(), switchPlayer: true });
    const picked = sim.controlledId;
    for (let i = 0; i < 30 && sim.state.ball.holderId === theirs[3].id; i++) sim.update(DT, emptyHumanIntent());
    expect(sim.controlledId).toBe(picked);
  });

  it('leaves a match nobody is playing alone', () => {
    const { sim, mine } = openPlay();
    sim.attract = true;
    sim.pickControlled();
    sim.engine.giveBallTo(mine[4].id);
    sim.update(DT, emptyHumanIntent());
    expect(sim.controlledId).toBe(-1);
  });
});
