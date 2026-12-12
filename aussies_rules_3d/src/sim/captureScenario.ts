import { emptyHumanIntent, type HumanIntent } from './match';
/** Fixed tick input trace, shared by CI browser capture and simulation tests. */
export function captureIntent(tick: number): HumanIntent {
  const h = emptyHumanIntent();
  const phase = Math.floor(tick / 180) % 6;
  // Straight run, right-angle cut, reversal, stop/dispose, and selection changes.
  const directions = [[1, 0], [0, 1], [-1, 0], [0, 0], [0, -1], [1, 0]];
  [h.moveX, h.moveZ] = directions[phase];
  h.sprint = phase < 3;
  h.kickHeld = phase === 3 && tick % 180 < 30;
  h.kickReleased = phase === 3 && tick % 180 === 30;
  h.handball = tick % 600 === 420;
  h.switchPlayer = tick % 600 === 0;
  h.tackle = tick % 240 === 120;
  return h;
}

/** Isolated acceptance fixtures, never enabled in normal play. */
export const PRESSURE_FIXTURES = ['pressure-kick', 'pressure-handball', 'pressure-tackle', 'pressure-escape'] as const;
export type PressureFixture = typeof PRESSURE_FIXTURES[number];
export function isPressureFixture(value: string): value is PressureFixture {
  return PRESSURE_FIXTURES.includes(value as PressureFixture);
}
export function setupPressureFixture(sim: import('./match').MatchSim, name: PressureFixture): void {
  sim.state.phase = 'live';
  sim.state.freeKick = null;
  const human = sim.state.players.find(p => p.id === sim.controlledId)!;
  const opponent = sim.state.players.find(p => p.team !== human.team && !p.onBench)!;
  const receiver = sim.state.players.find(p => p.team === human.team && p.id !== human.id && !p.onBench)!;
  // Keep the full roster but move uninvolved players away from the fixture.
  for (const p of sim.state.players) {
    p.x = (p.team === human.team ? -50 : 50); p.z = 30 + (p.id % 8) * 2;
    p.vx = 0; p.vz = 0; p.tackleCooldown = 0;
  }
  Object.assign(human, { x: 0, z: 0, facing: 0 });
  Object.assign(receiver, { x: 18, z: 6, facing: 0 });
  Object.assign(opponent, { x: name === 'pressure-tackle' ? 1.8 : 5, z: 0, facing: Math.PI });
  sim.engine.giveBallTo(name === 'pressure-tackle' ? opponent.id : human.id);
}
export function pressureIntent(name: PressureFixture, tick: number): HumanIntent {
  const h = emptyHumanIntent();
  if (name === 'pressure-tackle') h.tackle = tick === 0;
  else if (name === 'pressure-escape') { h.moveZ = -1; h.sprint = true; }
  else {
    h.kickHeld = name === 'pressure-kick' && tick < 12;
    h.kickReleased = name === 'pressure-kick' && tick === 12;
    h.handball = name === 'pressure-handball' && tick === 12;
  }
  return h;
}

/**
 * Isolated ball fixtures (#694). Never enabled in normal play.
 *
 * `ball-peel` exists because the peel is modelled and nothing shows it. A ball
 * landing on its point catches a shoulder and deflects: `point_bounce` 0.30 rad at
 * most, `phi = point_bounce * sin(2*tumble)`, zero for a flat landing and zero for a
 * nose-first one. That is invisible while the shipped profile is a sphere - which is
 * the whole reason the profile switch is an owner decision - so the capture has to
 * ask for the oval profile explicitly and put the ball on the ground at an angle.
 */
export const BALL_FIXTURES = ['ball-peel'] as const;
export type BallFixture = typeof BALL_FIXTURES[number];
export function isBallFixture(value: string): value is BallFixture {
  return BALL_FIXTURES.includes(value as BallFixture);
}

/** The tumble the fixture drops at: sin(2 * pi/4) = 1, the model's maximum peel. */
/**
 * The angle the peel fixture drops the ball at: `sin(2 * tumble)` is largest here, so a
 * landing on this angle peels by the model's maximum of `point_bounce` (0.30 rad).
 *
 * The tumble keeps advancing in flight (1.4 rad/m on the oval profile), so the angle the
 * ball *arrives* at is not this one - the capture around 2 m of flight lands near 3.8 rad,
 * which is still a shoulder and still peels by about 16 degrees. What the fixture pins is
 * that the ball leaves the hand on a shoulder rather than flat or nose-first (the two
 * angles where the model's peel term is zero).
 */
export const PEEL_TUMBLE = Math.PI / 4;

export function setupBallPeelFixture(sim: import('./match').MatchSim): void {
  const s = sim.state;
  s.phase = 'live';
  s.freeKick = null;
  sim.engine.drainEvents();
  // Park everyone: this fixture is about the ball, and a player touching it would
  // turn a repeatable drop into a contest.
  for (const p of s.players) {
    p.x = -70;
    p.z = 30 + (p.id % 8) * 2;
    p.vx = 0;
    p.vz = 0;
    p.tackleCooldown = 0;
  }
  Object.assign(s.ball, {
    mode: 'loose' as const,
    holderId: null,
    kickedById: null,
    kickedFromX: 0,
    kickedFromZ: 0,
    kickDistance: 0,
    kickedAt: 0,
    touched: false,
    bounced: false,
    lastDisposal: 'none' as const,
    handballedById: null,
    x: -6, y: 1.6, z: 0,
    vx: 5, vy: -1.5, vz: 0,
    spin: 0,
    tumble: PEEL_TUMBLE,
  });
}
