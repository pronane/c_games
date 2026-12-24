import { describe, expect, it } from 'vitest';
import { AFL_SETTINGS, slotOf, type PlayerState } from '../src/rules/types';
import { benchSpot } from '../src/render/players';
import { isOutOfBounds } from '../src/rules/field';
import { LEAST, planChanges, restOnBench, tire } from '../src/sim/interchange';
import { MatchSim, emptyHumanIntent } from '../src/sim/match';

const TICK = 1 / 60;
const start = (seed = 2, settings = {}) => {
  const sim = new MatchSim({ ...AFL_SETTINGS, seed, ...settings }, 'afl', 0);
  sim.attract = true;
  sim.start();
  return sim;
};

describe('tiredness', () => {
  const man = (endurance: number, stamina = 1) => ({ stamina, stats: { endurance } }) as PlayerState;
  const after = (p: PlayerState, speed: number, seconds: number) => {
    for (let t = 0; t < seconds; t += TICK) p.stamina = tire(p, speed, TICK);
    return p.stamina;
  };

  it('sprinting costs more than running the same distance, and lungs help', () => {
    expect(after(man(0.7), 8, 30)).toBeLessThan(after(man(0.7), 6, 40));
    expect(after(man(1), 6, 60)).toBeGreaterThan(after(man(0.4), 6, 60));
  });

  it('comes back when he eases off, faster on the bench, and never leaves the range', () => {
    const p = man(0.7, 0.5);
    const walked = after({ ...p }, 1.5, 30);
    const sat = { ...p };
    for (let i = 0; i < 1800; i++) sat.stamina = restOnBench(sat, TICK);
    expect(walked).toBeGreaterThan(0.5);
    expect(sat.stamina).toBeGreaterThan(walked);
    expect(after(man(0.1), 8.5, 600)).toBe(LEAST);
  });
});

describe('the bench is used', () => {
  it('sends the most tired off for the freshest, not the man on the controls, and stops at the cap', () => {
    const { state: s } = start();
    const on = s.players.filter((p) => p.team === 0 && !p.onBench);
    on.forEach((p, i) => { p.stamina = 0.9 - i * 0.03; });
    const worst = [...on].sort((a, b) => a.stamina - b.stamina);
    expect(planChanges(s, 0, false, -1).map((c) => c.off)).toEqual([worst[0].id, worst[1].id]);
    expect(planChanges(s, 0, true, worst[0].id).map((c) => c.off)).toEqual(worst.slice(1, 5).map((p) => p.id));
    s.rotations[0] = s.settings.rotationCap - 1;
    expect(planChanges(s, 0, true, -1)).toHaveLength(1);
    for (const p of s.players) p.stamina = 0.5;
    expect(planChanges(s, 1, true, -1)).toEqual([]); // no point in swapping one tired man for another
  });

  it('the new man takes the job, and the other his place on the bench', () => {
    const sim = start();
    const s = sim.state;
    const off = s.players.find((p) => p.team === 0 && p.role === 'halfBack')!;
    const on = s.players.find((p) => p.team === 0 && p.onBench)!;
    const [slot, x] = [slotOf(off), off.x];
    expect(sim.engine.interchange(0, off.id, on.id)).toBe(true);
    expect(on).toMatchObject({ role: 'halfBack', x, onBench: false });
    expect(slotOf(on)).toBe(slot);
    expect(slotOf(off)).toBeGreaterThanOrEqual(18);
  });

  it('through a whole match: changes only when play is dead, every place filled once', () => {
    const sim = start(7, { quarterSeconds: 150 });
    const s = sim.state;
    let field = '';
    const line = () => s.players.filter((p) => !p.onBench).map((p) => p.id).sort((a, b) => a - b).join();
    field = line();
    let changes = 0;
    for (let i = 0; i < 60 * 1200 && s.phase !== 'matchEnd'; i++) {
      sim.update(TICK, emptyHumanIntent());
      const now = line();
      if (now !== field) {
        changes++;
        field = now;
        expect(s.phase).toBe('centreBallUp');
        for (const t of [0, 1]) {
          const slots = s.players.filter((p) => p.team === t && !p.onBench).map(slotOf).sort((a, b) => a - b);
          expect(slots).toEqual(Array.from({ length: 18 }, (_, k) => k));
          const spots = s.players.filter((p) => p.team === t && p.onBench).map((p) => benchSpot(slotOf(p), p.team).x);
          expect(new Set(spots).size).toBe(5);
        }
      }
    }
    expect(s.phase).toBe('matchEnd');
    expect(changes).toBeGreaterThan(2);
    for (const t of [0, 1]) expect(s.rotations[t]).toBeLessThanOrEqual(s.settings.rotationCap);
    expect(s.players.filter((p) => p.distanceRun > 0).length).toBeGreaterThan(38);
  }, 60_000);

  it('the bench is outside the line and in front of the boards', () => {
    for (const team of [0, 1] as const) for (let k = 18; k < 23; k++) {
      const at = benchSpot(k, team);
      expect(isOutOfBounds(at.x, at.z, 0)).toBe(true);
      expect(Math.sign(at.x)).toBe(team === 0 ? -1 : 1);
    }
  });
});
