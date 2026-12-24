import { describe, expect, it } from 'vitest';
import { kickDrop, pickDisposalTiming } from '../src/render/players';
import { makeFreeKick } from '../src/rules/laws';
import { AFL_SETTINGS, PLAYER_HANDBALL_WINDUP_S, playerKickWindup, type MatchEvent, type PlayerState } from '../src/rules/types';
import { MatchSim, emptyHumanIntent, type HumanIntent } from '../src/sim/match';

/** The player's own kicks and handballs: press, swing, and then the ball goes (#482). */
interface Scene { sim: MatchSim; me: PlayerState; rival: PlayerState; events: MatchEvent[] }

function scene(): Scene {
  const sim = new MatchSim({ ...AFL_SETTINGS, seed: 5 }, 'afl', 0);
  sim.start();
  const on = sim.state.players.filter((p) => !p.onBench);
  on.forEach((p, i) => Object.assign(p, { x: -60 + (i % 9) * 3, z: -45 + Math.floor(i / 9) * 3, vx: 0, vz: 0 }));
  const me = on.find((p) => p.team === 0)!;
  Object.assign(me, { x: 0, z: 0, facing: 0 });
  const mate = on.find((p) => p.team === 0 && p.id !== me.id)!;
  Object.assign(mate, { x: 14, z: 0 });
  sim.state.phase = 'live';
  sim.engine.giveBallTo(me.id);
  sim.update(1 / 60, emptyHumanIntent());
  expect(sim.controlledId).toBe(me.id);
  return { sim, me, rival: on.find((p) => p.team === 1)!, events: [] };
}

function run(s: Scene, ticks: number, input: Partial<HumanIntent> = {}): void {
  for (let i = 0; i < ticks; i++) s.events.push(...s.sim.update(1 / 60, { ...emptyHumanIntent(), ...input }));
}

const disposals = (s: Scene, kind: string) => s.events.filter((e) => e.type === 'stat' && e.text === kind && e.playerId === s.me.id).length;

describe("the player's kick and handball", () => {
  it.each([
    ['handball', { handball: true }, PLAYER_HANDBALL_WINDUP_S],
    ['kick', { kickReleased: true }, playerKickWindup(0)],
  ] as const)('%s: he swings first, still holding it, and it goes exactly once', (kind, press, seconds) => {
    const s = scene();
    run(s, 1, press);
    const swing = Math.round(seconds * 60);
    for (let i = 0; i < swing - 2; i++) {
      expect(s.sim.state.ball.holderId).toBe(s.me.id);
      expect(pickDisposalTiming(s.me, s.sim.state.ball, false).secondsUntilContact).toBeGreaterThan(0);
      run(s, 1, press); // pressing again changes nothing
    }
    expect(disposals(s, kind)).toBe(0);
    run(s, 4);
    expect(s.sim.state.ball.mode).toBe('loose');
    run(s, 20);
    expect(disposals(s, kind)).toBe(1);
    expect(s.me.disposalWindup ?? null).toBeNull();
  });

  it('a kick he has held goes sooner, and the ball does not jump back to his hands', () => {
    expect(playerKickWindup(1)).toBeLessThan(playerKickWindup(0) / 2);
    const s = scene();
    run(s, 40, { kickHeld: true });
    const drawn = kickDrop(null, s.sim.kickCharge);
    run(s, 1, { kickReleased: true });
    let last = drawn;
    while (s.me.disposalWindup) {
      const now = kickDrop(s.me.disposalWindup, 0);
      expect(now).toBeGreaterThanOrEqual(last - 1e-9);
      last = now;
      run(s, 1);
    }
    expect(disposals(s, 'kick')).toBe(1);
  });

  it('is brought down in the act: the disposal never happens', () => {
    const s = scene();
    run(s, 1, { kickReleased: true });
    (s.sim as unknown as { rng: () => number }).rng = () => 0.5;
    (s.sim as unknown as { commitTackle(t: PlayerState, c: PlayerState): void }).commitTackle(s.rival, s.me);
    expect(s.me.disposalWindup ?? null).toBeNull();
    // Caught in the act, so the ball is jolted out rather than a free kick being paid.
    expect(s.sim.state.phase).toBe('live');
    expect(s.sim.state.ball.mode).toBe('loose');
    run(s, 30);
    expect(disposals(s, 'kick')).toBe(0);
  });

  it('losing the ball another way ends the swing', () => {
    const s = scene();
    run(s, 1, { handball: true });
    s.sim.engine.giveBallTo(s.rival.id);
    run(s, 20);
    expect(disposals(s, 'handball')).toBe(0);
    expect(s.me.disposalWindup ?? null).toBeNull();
  });

  it('a whistle ends the swing, and nothing goes off when play restarts', () => {
    const s = scene();
    run(s, 1, { kickReleased: true });
    s.sim.engine.awardFreeKick(makeFreeKick(1, s.rival.id, 0, 0, 'holdingTheMan'));
    run(s, 30);
    expect(disposals(s, 'kick')).toBe(0);
    expect(s.me.disposalWindup ?? null).toBeNull();
  });
});
