import { describe, expect, it } from 'vitest';
import { makeFreeKick } from '../src/rules/laws';
import { AFL_SETTINGS, type MatchEvent } from '../src/rules/types';
import { MatchSim, emptyHumanIntent } from '../src/sim/match';

/**
 * What a tackle leads to in the whole match, from the grab to whose ball it is (#495).
 * Law numbers are those of the 2026 Laws of Australian Football.
 */
const TICK = 1 / 60;

interface Setup { heldFor?: number; disposing?: boolean; roll?: number; protectedKick?: boolean; playedOn?: boolean }

function tackle({ heldFor = 0, disposing = false, roll = 0.5, protectedKick = false, playedOn = false }: Setup) {
  const sim = new MatchSim({ ...AFL_SETTINGS, seed: 3 });
  sim.attract = true;
  sim.start();
  const on = sim.state.players.filter((p) => !p.onBench);
  on.forEach((p, i) => Object.assign(p, { x: -60 + (i % 9) * 3, z: -40 + Math.floor(i / 9) * 3, vx: 0, vz: 0 }));
  const carrier = on.find((p) => p.team === 0)!;
  const tackler = on.find((p) => p.team === 1)!;
  sim.state.phase = 'live';
  sim.engine.giveBallTo(carrier.id);
  if (protectedKick || playedOn) sim.engine.awardFreeKick(makeFreeKick(0, carrier.id, 0, 0, 'mark', { isMark: true }));
  if (playedOn) sim.engine.callPlayOn();
  // Time on the ball before the tackler gets there.
  for (let i = 0; i < Math.round(heldFor * 60); i++) sim.engine.step(TICK);
  (sim as unknown as { rng: () => number }).rng = () => roll;
  const events: MatchEvent[] = [];
  for (let i = 0; i < 24 && !events.some((e) => e.type === 'tackle') && !sim.diagnostics.misses; i++) {
    // Hold them a stride apart: this is about the call, not the chase.
    Object.assign(carrier, { x: 0, z: 0, vx: 0, vz: 0 });
    Object.assign(tackler, { x: 1.75, z: 0, vx: 0, vz: 0 });
    carrier.disposalWindup = disposing ? { kind: 'kick', remaining: 0.2, duration: 0.28, aimX: 0, aimZ: 1, power: 0.5 } : null;
    if (!disposing) (sim as unknown as { tryAiActions: () => void }).tryAiActions = () => {};
    events.push(...sim.update(TICK, emptyHumanIntent()));
  }
  return { sim, carrier, tackler, events, tackled: events.some((e) => e.type === 'tackle') };
}

describe('tackles, end to end', () => {
  it('18.6.2: had his chance and did not use it - holding the ball, to the tackler', () => {
    const { sim, tackler, carrier, events } = tackle({ heldFor: 1.2 });
    expect(sim.state.freeKick).toMatchObject({ team: 1, takerId: tackler.id, reason: 'holdingTheBall' });
    expect(sim.state.ball.holderId).toBe(tackler.id);
    expect(events.filter((e) => e.type === 'freeKick')).toHaveLength(1);
    expect(carrier.down).toBe(true);
  });

  it('18.6.4: no chance yet and locked in - a ball-up, with the ball still under him', () => {
    const { sim, carrier, tackler } = tackle({});
    expect(sim.state.phase).toBe('ballUp');
    expect(sim.state.freeKick).toBeNull();
    expect(carrier.down && tackler.down).toBe(true);
    expect(Math.hypot(sim.state.ball.x - carrier.x, sim.state.ball.z - carrier.z)).toBeLessThan(3);
  });

  it('no chance yet, knocked out as he kicks - play on, and nobody has it', () => {
    const { sim, tackled, events } = tackle({ disposing: true });
    expect(tackled).toBe(true);
    expect(sim.state.phase).toBe('live');
    expect(sim.state.ball).toMatchObject({ mode: 'loose', holderId: null, lastDisposal: 'none', kickedById: null });
    expect(events.some((e) => e.type === 'freeKick' || e.type === 'ballUp')).toBe(false);
  });

  it('1.1: playing on from a mark is his chance, so there is no ball-up to be won', () => {
    expect(tackle({ playedOn: true }).sim.state.freeKick).toMatchObject({ team: 1, reason: 'holdingTheBall' });
  });

  it('a missed tackle leaves him the ball and play going on', () => {
    const { sim, carrier, tackler, tackled } = tackle({ roll: 0.01 });
    expect(tackled).toBe(false);
    expect(sim.diagnostics.misses).toBe(1);
    expect(sim.state.phase).toBe('live');
    expect(sim.state.ball.holderId).toBe(carrier.id);
    expect(tackler.down ?? false).toBe(false);
    expect(tackler.tackleCooldown).toBeGreaterThan(0.5); // he cannot go again at once
  });

  it('nobody is tackled while he lines up a mark or free kick', () => {
    const { sim, carrier, tackled } = tackle({ protectedKick: true });
    expect(tackled).toBe(false);
    expect(sim.tackleProbe.counts.attempt).toBe(0);
    expect(sim.state.ball.holderId).toBe(carrier.id);
  });
});
