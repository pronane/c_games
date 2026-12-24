import { describe, expect, it, vi } from 'vitest';
import { MatchSim, emptyHumanIntent } from '../src/sim/match';
import { AFL_SETTINGS } from '../src/rules/types';
import { WatchedMatch } from '../src/render/watchedMatch';
import { pickApproachTiming, type PlayerView } from '../src/render/players';

describe('a match nobody is playing', () => {
  it('plays every kick, handball, mark, tackle and pick-up it sees, and changes nothing', () => {
    const make = () => {
      const sim = new MatchSim({ ...AFL_SETTINGS, seed: 20261030, difficulty: 'afl' }, 'afl', 0);
      sim.attract = true;
      sim.start();
      return sim;
    };
    const sim = make();
    const alone = make();
    const played = new Map<string, number>();
    const forceOneShot = vi.fn((move: string) => { played.set(move, (played.get(move) ?? 0) + 1); });
    const views = new Map(sim.state.players.map((p) => [p.id, { motion: { forceOneShot, playToContact: forceOneShot } } as unknown as PlayerView]));
    const watched = new WatchedMatch();
    const wanted = new Map<string, number>();
    for (let i = 0; i < 3600; i++) {
      watched.before(sim.state);
      const events = sim.update(1 / 60, emptyHumanIntent());
      watched.after(sim.state, events, views);
      alone.update(1 / 60, emptyHumanIntent());
      for (const e of events) if (e.type === 'stat' && e.text) wanted.set(e.text, (wanted.get(e.text) ?? 0) + 1);
    }
    expect(played.get('kick')).toBe(wanted.get('kick'));
    expect(played.get('handball')).toBe(wanted.get('handball'));
    const marks = ['mark_chest', 'mark_jump', 'mark_speccy'].reduce((n, m) => n + (played.get(m) ?? 0), 0);
    expect(marks).toBeGreaterThan(0);
    expect(played.get('pickup')).toBeGreaterThan(0);
    expect(sim.state.ball).toEqual(alone.state.ball);
  });

  it('does not reach for a ball that is flying away from him', () => {
    const sim = new MatchSim({ ...AFL_SETTINGS, seed: 42 });
    sim.start();
    const [kicker] = sim.state.players.filter((p) => !p.onBench);
    for (const p of sim.state.players) { p.x = -50; p.z = 40; p.vx = p.vz = 0; }
    Object.assign(kicker, { x: 0, z: 0, vx: 4, vz: 0 });
    Object.assign(sim.state.ball, { mode: 'loose', holderId: null, x: 1, y: 1.8, z: 0, vx: 20, vy: 5, vz: 0 });
    expect(pickApproachTiming(kicker, sim.state)).toBeNull();
    Object.assign(sim.state.ball, { vx: -8, vy: -1 });
    expect(pickApproachTiming(kicker, sim.state)).not.toBeNull();
  });
});
