import { describe, expect, it } from 'vitest';
import { DRILLS, Practice } from '../src/modes/practice';
import { AFL_SETTINGS } from '../src/rules/types';
import { MatchSim, emptyHumanIntent, type HumanIntent } from '../src/sim/match';

const TICK = 1 / 60;
const key = (a: string) => `<${a}>`;

function start(id: string, difficulty: 'rookie' | 'club' | 'afl' = 'afl') {
  const sim = new MatchSim({ ...AFL_SETTINGS, seed: 5, quarterSeconds: 300 }, difficulty, 0);
  sim.start();
  const p = new Practice(sim);
  p.index = DRILLS.findIndex((d) => d.id === id);
  (p as unknown as { begin(): void }).begin();
  return { sim, p };
}

/** What a new player who does as he is told would press. */
function play(id: string, hands: (sim: MatchSim, p: Practice, tick: number) => Partial<HumanIntent>, seconds = 24) {
  const { sim, p } = start(id);
  let tries = 1;
  for (let i = 0; i < seconds * 60; i++) {
    const human = { ...emptyHumanIntent(), ...hands(sim, p, i) };
    p.step(sim.update(TICK, human), human.tackle, TICK);
    if (p.news === 'WELL DONE') return { sim, p, tries, seconds: i / 60 };
    if (p.news) { tries++; p.news = null; }
  }
  throw new Error(`${id} not managed in ${seconds} s (${tries} tries)`);
}
const at = (p: { x: number; z: number }, q: { x: number; z: number }) => {
  const d = Math.hypot(q.x - p.x, q.z - p.z) || 1;
  return { moveX: (q.x - p.x) / d, moveZ: (q.z - p.z) / d };
};

describe('practice (#504)', () => {
  it('run and bounce', () => { play('run', () => ({ moveX: 1, sprint: true })); });
  it('handball', () => { play('handball', (sim, p, i) => ({ ...at(p.you, sim.state.players[8]), handball: i === 30 })); });
  it('kick', () => {
    play('kick', (sim, p, i) => ({ ...at(p.you, sim.state.players[13]), kickHeld: i % 120 > 20 && i % 120 < 50, kickReleased: i % 120 === 50 }));
  });
  it('mark, with the stick left alone', () => { play('mark', () => ({})); });
  it('tackle', () => {
    play('tackle', (sim, p) => {
      const b = sim.state.ball;
      // Within 2 m of the man, as he is told. The ball is carried in front of a man running away.
      const him = sim.state.players.find((q) => q.id === b.holderId) ?? b;
      return { ...at(p.you, b), sprint: true, tackle: Math.hypot(him.x - p.you.x, him.z - p.you.z) < 2 };
    });
  });
  it('ruck', () => { play('ruck', (sim) => ({ tackle: sim.state.phase === 'live' && sim.state.ball.vy < 1, moveZ: 1 })); });
  it('set shot', () => {
    let held = 0;
    play('setShot', (sim, p) => {
      const back = sim.state.phase === 'freeKick' && Math.hypot(p.you.x - sim.state.freeKick!.markX, p.you.z - sim.state.freeKick!.markZ);
      if (back === false) { held = 0; return {}; }
      if (held === 0 && back < 6) return {};
      held++;
      if (held < 55) return { kickHeld: true };
      held = 0;
      return { kickReleased: true };
    }, 90);
  });

  it('goes from one to the next, and to the end', () => {
    const { sim, p } = start('run');
    expect(p.text(key)).toContain('1 / 7');
    for (let i = 0; i < 20 * 60 && p.index === 0; i++) p.step(sim.update(TICK, { ...emptyHumanIntent(), moveX: 1, sprint: true }), false, TICK);
    expect(p.drill.id).toBe('handball');
    expect(sim.controlledId).toBe(p.you.id);
    expect(sim.state.players.filter((q) => !q.onBench)).toHaveLength(2);
  });

  it('sets the drill up again when it is not managed, and the siren never goes', () => {
    const { sim, p } = start('handball');
    const seen: string[] = [];
    for (let i = 0; i < 60 * 60; i++) {
      p.step(sim.update(TICK, emptyHumanIntent()), false, TICK);
      if (p.news) { seen.push(p.news); p.news = null; }
    }
    expect(seen.length).toBeGreaterThan(0);
    expect(new Set(seen)).toEqual(new Set(['TRY AGAIN']));
    expect(p.drill.id).toBe('handball');
    expect(sim.state.clock.quarter).toBe(1);
  });

  it('only names controls that exist, and asks for nothing the game does not do', () => {
    for (const d of DRILLS) expect(d.ask(key).length, d.id).toBeGreaterThan(20);
    const { p } = start('tackle');
    expect(p.text(key)).toContain('<tackle>');
  });
});
