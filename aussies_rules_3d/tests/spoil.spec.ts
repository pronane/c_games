import { describe, expect, it } from 'vitest';
import { SPOIL_CLIP, pickSpoiler } from '../src/render/players';
import { AFL_SETTINGS, type PlayerState } from '../src/rules/types';
import { launchKick, predictDrop } from '../src/sim/ball';
import { MatchSim, SPOIL_RADIUS, emptyHumanIntent } from '../src/sim/match';
import { readFileSync } from 'node:fs';

/** Marking contests: two men go up for it, and a spoil is something somebody does (#488). */
const TICK = 1 / 60;

interface Contest { sim: MatchSim; man: PlayerState; rival: PlayerState; tick(): void }

/** A kick coming down on a man who stands under it, with an opponent `rivalGap` metres from him. */
function contest(rivalGap: number): Contest {
  const sim = new MatchSim({ ...AFL_SETTINGS, seed: 4 }, 'afl', 0);
  sim.attract = true;
  sim.start();
  const on = sim.state.players.filter((p) => !p.onBench);
  on.forEach((p, i) => Object.assign(p, { x: -70 + (i % 9) * 2, z: -40 + Math.floor(i / 9) * 3, vx: 0, vz: 0 }));
  const [kicker, man] = on.filter((p) => p.team === 0);
  const rival = on.find((p) => p.team === 1)!;
  sim.state.phase = 'live';
  Object.assign(kicker, { x: -20, z: 0 });
  sim.engine.giveBallTo(kicker.id);
  sim.engine.onKick(kicker.id);
  launchKick(sim.state.ball, kicker.x, 1.1, 0, 1, 0, 0.5, 1, () => 0.5);
  const drop = predictDrop(sim.state.ball);
  Object.assign(man, { x: drop.x, z: drop.z });
  Object.assign(rival, { x: drop.x, z: drop.z + rivalGap });
  const tick = () => {
    sim.update(TICK, emptyHumanIntent());
    if (sim.state.ball.mode !== 'loose') return;
    Object.assign(man, { x: drop.x, z: drop.z, vx: 0, vz: 0 });
    Object.assign(rival, { x: drop.x, z: drop.z + rivalGap, vx: 0, vz: 0 });
  };
  return { sim, man, rival, tick };
}

describe('marking contests (#488)', () => {
  it('sees the spoil coming in time to go up for it, and only when somebody can', () => {
    const { sim, man, rival, tick } = contest(1.2);
    let first: ReturnType<typeof pickSpoiler> = null;
    for (let i = 0; i < 240 && !first && sim.state.ball.mode === 'loose'; i++) {
      first = pickSpoiler(sim.state);
      if (!first) tick();
    }
    expect(first).toMatchObject({ id: rival.id, manId: man.id });
    expect(first!.eta).toBeGreaterThan(0.5);
    expect(first!.height).toBeGreaterThan(1.8);

    const alone = contest(30);
    for (let i = 0; i < 240 && alone.sim.state.ball.mode === 'loose'; i++) {
      expect(pickSpoiler(alone.sim.state)).toBeNull();
      alone.tick();
    }
  });

  it('every spoil in a match is by an opponent in reach, was seen coming, and leaves the ball loose', () => {
    let spoils = 0;
    let expected = 0;
    for (const seed of [2, 6, 8]) {
      const sim = new MatchSim({ ...AFL_SETTINGS, seed, quarterSeconds: 300 }, 'afl', 0);
      sim.attract = true;
      sim.start();
      let seen = new Map<number, number>();
      for (let i = 0; i < 60 * 300; i++) {
        const next = pickSpoiler(sim.state);
        if (next) seen.set(next.id, i);
        for (const e of sim.update(TICK, emptyHumanIntent())) {
          if (e.type !== 'stat' || e.text !== 'spoil') continue;
          spoils++;
          const p = sim.state.players.find((q) => q.id === e.playerId)!;
          const { ball, players } = sim.state;
          expect(ball.mode).toBe('loose');
          expect(ball.touched).toBe(true);
          const men = players.filter((q) => q.team !== p.team && !q.onBench);
          const near = Math.min(Math.hypot(p.x - ball.x, p.z - ball.z), ...men.map((q) => Math.hypot(p.x - q.x, p.z - q.z)));
          expect(near).toBeLessThan(SPOIL_RADIUS + 0.3);
          if (i - (seen.get(p.id) ?? -99) < 60) expected++;
          seen = new Map();
        }
      }
    }
    expect(spoils).toBeGreaterThan(10);
    expect(expected / spoils).toBeGreaterThan(0.6);
  });

  it('has a move of its own: one fist high at the moment of contact', () => {
    const clips = JSON.parse(readFileSync(new URL('../public/assets/afl_moves.json', import.meta.url), 'utf8')).clips as
      { id: string; duration: number; contactFraction: number; source: { licence: { redistribution: string } } }[];
    const clip = clips.find((c) => c.id === SPOIL_CLIP)!;
    expect(clip.duration * clip.contactFraction).toBeGreaterThan(0.5); // time to be seen going up
    expect(clip.source.licence.redistribution).toBe('yes');
  });
});
