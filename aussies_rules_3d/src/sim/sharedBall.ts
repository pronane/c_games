/**
 * The shared ball model, in TypeScript (#781 S3).
 *
 * This is a transcription of `shared/sports_core/ball_physics.h`, not a second
 * model. Every arithmetic operation is rounded to IEEE-754 binary32 the moment
 * it happens, because that is what the C does (`float`), and the point of the
 * exercise is that the browser and the C engine agree bit for bit rather than
 * "roughly". `tests/sharedBallVectors.spec.ts` runs the recorded frames from
 * `shared/sports_core/contracts/ball_physics_vectors.json` through this file and
 * requires exact equality — no epsilon, all twelve cases, every frame.
 *
 * The order of operations is the contract (steps 1–8 in the header): snapshot,
 * Magnus, drag, horizontal, vertical, ground contact solved inside the step,
 * bounce-or-absorb, rolling. Do not reorder them to "clean up" the maths.
 *
 * Written from the header the same way `tests/test_ball_physics_vectors.py` was,
 * so a divergence means the C changed, the spec changed, or this port drifted —
 * never that one is "close enough".
 */

export const SPORTS_BALL_MODEL_VERSION = 2;

export const SURFACE_GRASS = 0;
export const SURFACE_HARD = 1;

export interface SportsBallParams {
  gravity: number;
  radius: number;
  /** 1/s, the drag every shipped game actually had: v -= v*k*dt */
  dragLinear: number;
  /** 1/m, real air: v -= v*(k*|v|)*dt */
  dragQuadratic: number;
  /** with speed gain 0: sideways acceleration per unit spin, m/s^2 */
  magnus: number;
  /** 0 = constant lateral acceleration (the shipped games), 1 = a = magnus*spin*|v| */
  magnusSpeedGain: number;
  magnusAltitudeMin: number;
  spinDecay: number;
  rollDrag: number;
  restitution: [number, number];
  friction: [number, number];
  spinBounce: number;
  bounceVariation: number;
  minBounceSpeed: number;
}

export interface SportsBallState {
  x: number;
  y: number;
  z: number;
  vx: number;
  vy: number;
  vz: number;
  /** The game's own spin unit: a normalised nudge in the C games, rad/s physically. */
  spin: number;
  inFlight: boolean;
}

export interface SportsBallStepResult {
  /** Ground contact this step, the ball stayed in flight. */
  bounced: boolean;
  /** Ground contact this step, the flight ended. */
  landed: boolean;
}

const f = Math.fround;
const add = (a: number, b: number) => f(a + b);
const sub = (a: number, b: number) => f(a - b);
const mul = (a: number, b: number) => f(a * b);
const div = (a: number, b: number) => f(a / b);
const sqrtf = (a: number) => f(Math.sqrt(a));
/** fmaxf(0, x) and friends: exact, no rounding needed. */
const fmax = (a: number, b: number) => (a > b ? a : b);
const EPS = f(1e-6);
const HALF = 0.5;

function speed3(state: SportsBallState): number {
  return sqrtf(add(add(mul(state.vx, state.vx), mul(state.vy, state.vy)),
    mul(state.vz, state.vz)));
}

function horizontalSpeed(state: SportsBallState): number {
  return sqrtf(add(mul(state.vx, state.vx), mul(state.vz, state.vz)));
}

/**
 * One fixed step of the shared model. Mutates `ball`, as the C does.
 *
 * `rng01` is supplied by the caller: the model never draws its own randomness,
 * which is what keeps the rules engine able to replay a match.
 */
export function sportsBallStep(
  ball: SportsBallState,
  p: SportsBallParams,
  surface: number,
  dt: number,
  rng01: number,
): SportsBallStepResult {
  const result: SportsBallStepResult = { bounced: false, landed: false };
  const restitution = p.restitution[surface] ?? p.restitution[0];
  const friction = p.friction[surface] ?? p.friction[0];

  // 1. Snapshot: the integration below needs the pre-impulse velocity.
  const prevX = ball.x;
  const prevZ = ball.z;
  const prevVx = ball.vx;
  const prevVz = ball.vz;

  // 2. Magnus: perpendicular to the horizontal velocity, so it curves the path
  //    rather than shoving the ball sideways in the world.
  if (ball.inFlight && p.magnus !== 0 && Math.abs(ball.spin) > 0.001 &&
      ball.y >= p.magnusAltitudeMin) {
    const hs = horizontalSpeed(ball);
    if (hs > 0.001) {
      let accel = mul(ball.spin, p.magnus);
      if (p.magnusSpeedGain > 0) {
        accel = mul(accel, speed3(ball));
      }
      ball.vx = add(ball.vx, mul(mul(div(-prevVz, hs), accel), dt));
      ball.vz = add(ball.vz, mul(mul(div(prevVx, hs), accel), dt));
      ball.spin = mul(ball.spin, fmax(0, sub(1, mul(p.spinDecay, dt))));
    }
  }

  // 3. Drag: linear then quadratic, each only when its own coefficient is set,
  //    so the zero path is bit-identical to the model before the term existed.
  if (ball.inFlight && p.dragLinear > 0) {
    const k = mul(p.dragLinear, dt);
    ball.vx = sub(ball.vx, mul(ball.vx, k));
    ball.vy = sub(ball.vy, mul(ball.vy, k));
    ball.vz = sub(ball.vz, mul(ball.vz, k));
  }
  if (ball.inFlight && p.dragQuadratic > 0) {
    const speed = speed3(ball);
    if (speed > EPS) {
      const k = mul(mul(p.dragQuadratic, speed), dt);
      ball.vx = sub(ball.vx, mul(ball.vx, k));
      ball.vy = sub(ball.vy, mul(ball.vy, k));
      ball.vz = sub(ball.vz, mul(ball.vz, k));
    }
  }

  // 4. Horizontal integration: the average of pre- and post-impulse velocity,
  //    which is why Magnus and drag have to be applied above rather than after.
  ball.x = add(ball.x, mul(mul(add(prevVx, ball.vx), HALF), dt));
  ball.z = add(ball.z, mul(mul(add(prevVz, ball.vz), HALF), dt));

  if (ball.inFlight) {
    // 5. Vertical integration, then 6. ground contact solved inside this step.
    const nextY = sub(add(ball.y, mul(ball.vy, dt)),
      mul(mul(mul(HALF, p.gravity), dt), dt));
    if (nextY <= p.radius) {
      const disc = add(mul(ball.vy, ball.vy),
        mul(mul(2, p.gravity), fmax(0, sub(ball.y, p.radius))));
      let tLand = div(add(ball.vy, sqrtf(disc)), p.gravity);
      if (tLand < 0) tLand = 0;
      if (tLand > dt) tLand = dt;
      const tRoll = sub(dt, tLand);
      const dragRoll = fmax(0, sub(1, mul(p.rollDrag, tRoll)));
      const rollFactor = mul(mul(tRoll, add(1, dragRoll)), HALF);
      const ax = div(sub(ball.vx, prevVx), dt);
      const az = div(sub(ball.vz, prevVz), dt);
      ball.x = add(add(add(prevX, mul(prevVx, tLand)),
        mul(mul(mul(HALF, ax), tLand), tLand)), mul(ball.vx, rollFactor));
      ball.z = add(add(add(prevZ, mul(prevVz, tLand)),
        mul(mul(mul(HALF, az), tLand), tLand)), mul(ball.vz, rollFactor));
      const vyImpact = sub(ball.vy, mul(p.gravity, tLand));

      // 7. Bounce, or absorb and end the flight.
      if (restitution > 0 && Math.abs(vyImpact) >= p.minBounceSpeed) {
        let e = restitution;
        if (p.bounceVariation > 0) {
          const u = Math.min(Math.max(rng01, 0), 1);
          e = mul(restitution, add(1, mul(p.bounceVariation, sub(mul(2, u), 1))));
        }
        if (e < 0) e = 0;
        if (e > 0.98) e = f(0.98); // never gain energy off the ground
        ball.vy = mul(-vyImpact, e);
        ball.vx = mul(ball.vx, friction);
        ball.vz = mul(ball.vz, friction);
        ball.spin = mul(ball.spin, p.spinBounce);
        ball.y = p.radius;
        ball.inFlight = true;
        result.bounced = true;
      } else {
        ball.vx = mul(ball.vx, dragRoll);
        ball.vz = mul(ball.vz, dragRoll);
        ball.y = p.radius;
        ball.vy = 0;
        ball.spin = 0;
        ball.inFlight = false;
        result.landed = true;
      }
    } else {
      ball.y = nextY;
      ball.vy = sub(ball.vy, mul(p.gravity, dt));
    }
  } else {
    // 8. Rolling on the ground.
    const drag = fmax(0, sub(1, mul(p.rollDrag, dt)));
    ball.vx = mul(ball.vx, drag);
    ball.vz = mul(ball.vz, drag);
  }

  return result;
}

/**
 * The oval Sherrin, as `shared/sports_core/params/ball_aussie.txt` states it.
 *
 * These numbers are the translation of what `src/sim/ball.ts` shipped: linear
 * drag 0.06, restitution 0.52 with the ±15% bounce variation it drew from the
 * match RNG, ground friction 0.8, roll decay 1.4, spin bounce 0.6, and the
 * constant 1.4 m/s² per unit spin that was its Magnus.
 */
export const AUSSIE_BALL_PARAMS: Readonly<SportsBallParams> = Object.freeze({
  gravity: f(9.81),
  radius: f(0.15),
  dragLinear: f(0.06),
  dragQuadratic: 0,
  magnus: f(1.4),
  magnusSpeedGain: 0,
  magnusAltitudeMin: 0,
  spinDecay: f(0.35),
  rollDrag: f(1.4),
  restitution: [f(0.52), f(0.62)] as [number, number],
  friction: [f(0.8), f(0.86)] as [number, number],
  spinBounce: f(0.6),
  bounceVariation: f(0.15),
  minBounceSpeed: f(0.6),
});
