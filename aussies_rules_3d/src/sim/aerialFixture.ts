import type { MatchSim } from './match';
import { launchKick, predictDrop } from './ball';
import { contestContext } from '../render/contestContext';

/** Setup-only probes: never inject a result, touch or possession after launch. */
export const AERIAL_FIXTURES = ['aerial-contest', 'aerial-ground', 'boundary-kick', 'boundary-throw-in'] as const;
export type AerialFixture = typeof AERIAL_FIXTURES[number];
export function isAerialFixture(value: string): value is AerialFixture {
  return AERIAL_FIXTURES.includes(value as AerialFixture);
}
export function setupAerialFixture(sim: MatchSim, fixture: AerialFixture) {
  const s = sim.state;
  s.phase = 'live'; s.freeKick = null;
  sim.engine.drainEvents(); // discard the unrelated start-of-match ball-up event
  sim.holdControl = true; // the flight is the subject: control stays with the kicker
  const kicker = sim.controlled()!;
  const receiver = s.players.find(p => !p.onBench && p.team === kicker.team && p.id !== kicker.id)!;
  const defender = s.players.find(p => !p.onBench && p.team !== kicker.team)!;
  for (const p of s.players) {
    p.x = -60; p.z = p.team === kicker.team ? 35 : -35;
    p.vx = p.vz = 0; p.tackleCooldown = 0;
  }
  if (fixture === 'boundary-throw-in') {
    // Fresh neutral loose ball: no kick/touch/bounce attribution is invented.
    if (s.ball.kickedById !== null || s.ball.lastDisposal !== 'none') throw new Error('Neutral fixture requires a fresh match');
    Object.assign(s.ball, { mode: 'loose', holderId: null, x: 0, y: 0.15, z: 72.7,
      vx: 0, vy: 0, vz: 12, spin: 0 });
    return { fixture, kicker: null, receiver: receiver.id, defender: defender.id,
      predictedDrop: predictDrop(s.ball) };
  }
  kicker.x = fixture === 'boundary-kick' ? 0 : -28;
  kicker.z = fixture === 'boundary-kick' ? 60 : 0;
  sim.engine.giveBallTo(kicker.id);
  sim.engine.onKick(kicker.id);
  launchKick(s.ball, kicker.x, 1.1, kicker.z, fixture === 'boundary-kick' ? 0 : 1,
    fixture === 'boundary-kick' ? 1 : 0, 0.65, 1, () => 0.5);
  const drop = predictDrop(s.ball);
  // Move the kicker behind release to avoid an immediate self-catch. No kick
  // distance/touch/bounce metadata is fabricated; normal flight accumulates it.
  kicker.x -= 5;
  if (fixture === 'aerial-contest') {
    receiver.x = drop.x; receiver.z = drop.z;
    defender.x = drop.x; defender.z = drop.z + 2;
  }
  return { fixture, kicker: kicker.id, receiver: receiver.id, defender: defender.id, predictedDrop: drop };
}
export function aerialObservation(sim: MatchSim, tick: number) {
  const context = contestContext(sim.state);
  const b = sim.state.ball;
  return { tick, phase: sim.state.phase, clock: { ...sim.state.clock }, ball: { ...b }, predictedDrop: b.mode === 'loose' ? predictDrop(b) : null,
    landingPlayers: context.players.map(p => ({ id: p.id, team: p.team, x: p.x, z: p.z,
      vx: p.vx, vz: p.vz, actionTiming: null })),
    freeKick: sim.state.freeKick ? { ...sim.state.freeKick } : null };
}
