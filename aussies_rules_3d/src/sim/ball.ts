/** Ball physics for an oval Sherrin-style football. */
import { BallState, FIELD } from '../rules/types';
import { isOutOfBounds } from '../rules/field';
import {
  AUSSIE_BALL_PARAMS, AUSSIE_OVAL_BALL_PARAMS, SportsBallParams, SportsBallState, sportsBallStep,
} from './sharedBall';

export const BALL_RADIUS = 0.15;
export const GRAVITY = 9.81;
const AIR_DRAG = 0.06;
const BOUNCE_RESTITUTION = 0.52;
const GROUND_FRICTION = 0.8;
const ROLL_FRICTION = 1.4; // per-second decay of rolling speed

/**
 * Which ball model the rules engine is stepped with (#781 S3).
 *
 * `legacy` is the integrator this file has always had. `shared` is the one in
 * `shared/sports_core/ball_physics.c`, transcribed in `./sharedBall.ts` and
 * proven frame-for-frame against the recorded C vectors. They are not
 * interchangeable in effect: the shared model integrates with the average of
 * pre- and post-impulse velocity rather than explicit Euler, solves the ground
 * contact inside the step instead of at frame boundaries, and curves spin
 * perpendicular to travel instead of always towards +z. Over a long kick that
 * moves where the ball comes to rest by a few metres, so switching it is a
 * gameplay decision rather than a refactor — see BALL_PHYSICS.md.
 *
 * One entry point (`stepBall`) so the rules engine never knows which model it is
 * downstream of; the legacy integrator is deleted in the slice that flips this.
 */
export type BallModel = 'legacy' | 'shared';

let ballModel: BallModel = 'shared';

/**
 * The profile the ball is stepped with (#694).
 *
 * The shipped game plays `AUSSIE_BALL_PARAMS`: a sphere at `ball_aussie.txt`'s
 * numbers. Switching games onto a profile is an owner decision - it moves every
 * bounce - so the default stays where it is, and the *capture* that would justify a
 * switch is the only thing allowed to change it. `setBallParams` is that door, and
 * `tests/ballTumble.spec.ts` pins the default so it cannot be walked through by
 * accident.
 */
let ballParams: Readonly<SportsBallParams> = AUSSIE_BALL_PARAMS;

export function activeBallParams(): Readonly<SportsBallParams> {
  return ballParams;
}

/** Capture-only. Nothing in the shipped game calls this. */
export function setBallParams(params: Readonly<SportsBallParams>): void {
  ballParams = params;
}

/** The oval profile, named so a capture leg can ask for it by intent. */
export const BALL_PROFILES = {
  shipped: AUSSIE_BALL_PARAMS,
  oval: AUSSIE_OVAL_BALL_PARAMS,
} as const;

export function activeBallModel(): BallModel {
  return ballModel;
}

export function setBallModel(model: BallModel): void {
  ballModel = model;
}

function makeStepResult(ball: BallState): BallStepResult {
  return {
    prevX: ball.x,
    prevY: ball.y,
    prevZ: ball.z,
    bounced: false,
    crossedBoundary: false,
    crossedGoalLine: false,
    goalLineSide: 1,
    postHit: null,
  };
}

/**
 * One step of whichever flight model is active, with no posts, goal lines or
 * boundary - the part of the step that moves the ball. Used by `stepBall` (which
 * then does the collision work) and by `predictDrop`, which must not care about
 * the boundary. Returns true if the ball bounced this step.
 */
function stepFlight(
  ball: BallState, dt: number, rng: () => number,
  params: Readonly<SportsBallParams> = activeBallParams(),
): boolean {
  const res = makeStepResult(ball);
  if (ballModel === 'shared') {
    stepFlightShared(ball, dt, rng, res, params);
  } else {
    stepFlightLegacy(ball, dt, rng, res);
  }
  return res.bounced;
}

export interface BallStepResult {
  /** Previous position (for line-crossing detection). */
  prevX: number;
  prevY: number;
  prevZ: number;
  /** Set when the ball hits the ground this step. */
  bounced: boolean;
  /** Set when the ball crosses the boundary line this step. */
  crossedBoundary: boolean;
  /** Set when the ball crosses a goal line this step (x ≈ ±goalLineX). */
  crossedGoalLine: boolean;
  /** Which goal line: +1 east, -1 west. */
  goalLineSide: 1 | -1;
  /** Post collision this step, if any. */
  postHit: 'goalPost' | 'behindPost' | null;
}

export function stepBall(
  ball: BallState, dt: number, rng: () => number,
  params: Readonly<SportsBallParams> = activeBallParams(),
): BallStepResult {
  const res = makeStepResult(ball);

  if (ball.mode === 'held' || ball.mode === 'heldUmpire' || ball.mode === 'dead') {
    return res;
  }

  if (stepFlight(ball, dt, rng, params)) res.bounced = true;

  // post collisions (padded posts sit on the goal line, loaded from validated FIELD data)
  const nearGoalLine = Math.abs(Math.abs(ball.x) - FIELD.goalLineX) < 0.35;
  const maxPostH = Math.max(FIELD.goalPostHeight, FIELD.behindPostHeight) + 0.4;
  if (nearGoalLine && ball.y < maxPostH) {
    const az = Math.abs(ball.z);
    const dGoal = Math.abs(az - FIELD.goalPostHalf);
    const dBehind = Math.abs(az - FIELD.behindPostHalf);
    if (dGoal < FIELD.postCollisionHalfWidth && ball.y < FIELD.goalPostHeight) {
      res.postHit = 'goalPost';
      ball.vx = -ball.vx * 0.4;
      ball.vz += (ball.z > 0 ? 1 : -1) * 2.5;
    } else if (dBehind < FIELD.postCollisionHalfWidth && ball.y < FIELD.behindPostHeight) {
      res.postHit = 'behindPost';
      ball.vx = -ball.vx * 0.4;
      ball.vz += (ball.z > 0 ? 1 : -1) * 2.5;
    }
  }

  // goal line crossing (between the behind posts)
  const goalLineX = FIELD.goalLineX;
  if (res.prevX < goalLineX && ball.x >= goalLineX && Math.abs(ball.z) <= FIELD.behindPostHalf + 0.2) {
    res.crossedGoalLine = true;
    res.goalLineSide = 1;
  } else if (res.prevX > -goalLineX && ball.x <= -goalLineX && Math.abs(ball.z) <= FIELD.behindPostHalf + 0.2) {
    res.crossedGoalLine = true;
    res.goalLineSide = -1;
  }

  // boundary crossing
  if (!res.crossedGoalLine && isOutOfBounds(ball.x, ball.z, BALL_RADIUS)) {
    res.crossedBoundary = true;
  }

  return res;
}

/**
 * The integrator this file shipped: explicit Euler, spin always towards +z,
 * ground contact at frame boundaries. Kept verbatim until the shared model is
 * chosen, so the A/B in tests/ballModelAb.spec.ts compares against the real
 * thing rather than a remembered approximation.
 */
function stepFlightLegacy(ball: BallState, dt: number, rng: () => number, res: BallStepResult): void {
  // aerodynamics: drag opposes velocity, slight magnus from spin
  const speed = Math.hypot(ball.vx, ball.vy, ball.vz);
  const drag = AIR_DRAG * speed;
  if (speed > 0.001) {
    ball.vx -= (ball.vx / speed) * drag * dt;
    ball.vy -= (ball.vy / speed) * drag * dt;
    ball.vz -= (ball.vz / speed) * drag * dt;
  }
  // spin curves the ball in flight (drop punt swings)
  ball.vz += ball.spin * dt * 1.4;
  ball.spin *= 1 - 0.35 * dt;

  ball.vy -= GRAVITY * dt;
  ball.x += ball.vx * dt;
  ball.y += ball.vy * dt;
  ball.z += ball.vz * dt;

  // ground bounce
  if (ball.y <= BALL_RADIUS && ball.vy < 0) {
    ball.y = BALL_RADIUS;
    ball.vy = -ball.vy * BOUNCE_RESTITUTION * (0.85 + rng() * 0.3);
    ball.vx *= GROUND_FRICTION;
    ball.vz *= GROUND_FRICTION;
    ball.spin *= 0.6;
    if (Math.abs(ball.vy) < 0.6) ball.vy = 0;
    res.bounced = true;
  } else if (ball.y <= BALL_RADIUS + 0.02 && Math.abs(ball.vy) < 0.3) {
    // rolling on the ground: apply rolling friction
    const f = Math.max(0, 1 - ROLL_FRICTION * dt);
    ball.vx *= f;
    ball.vz *= f;
    ball.y = BALL_RADIUS;
    ball.vy = 0;
  }
}

/**
 * The shared model from shared/sports_core (#781), transcribed in ./sharedBall.ts.
 *
 * The Aussie ball state has no explicit "in flight" flag, so it is derived from
 * the same condition the legacy integrator used to enter its rolling branch: on
 * the ground and not moving vertically means rolling, and the shared step's
 * rolling branch then applies the identical decay.
 */
function stepFlightShared(
  ball: BallState, dt: number, rng: () => number, res: BallStepResult,
  params: Readonly<SportsBallParams> = activeBallParams(),
): void {
  const rolling = ball.y <= BALL_RADIUS + 0.02 && Math.abs(ball.vy) < 0.3;
  const state: SportsBallState = {
    x: Math.fround(ball.x),
    y: Math.fround(ball.y),
    z: Math.fround(ball.z),
    vx: Math.fround(ball.vx),
    vy: Math.fround(ball.vy),
    vz: Math.fround(ball.vz),
    spin: Math.fround(ball.spin),
    inFlight: !rolling,
    // #694: the orientation is state, so it goes into the step and comes back out.
    // The shared model advances it only for an oval ball (`axisRatio > 1`), which
    // is why the shipped sphere profile leaves it untouched - but restarting it
    // from zero every step, as this used to, would restart the oval's drag area
    // and its peel every frame the moment the profile changed.
    tumble: Math.fround(ball.tumble),
  };
  // The model never draws randomness itself; the match RNG supplies the sample.
  // Sampled only when bounce variation is switched on, which is the convention
  // Gaelic uses, so a parameter set with deterministic bounces consumes no
  // randomness at all and replays identically from the same seed.
  const rng01 = params.bounceVariation > 0 ? rng() : 0.5;
  const result = sportsBallStep(state, params, 0, Math.fround(dt), rng01);
  ball.x = state.x;
  ball.y = state.y;
  ball.z = state.z;
  ball.vx = state.vx;
  ball.vy = state.vy;
  ball.vz = state.vz;
  ball.spin = state.spin;
  ball.tumble = state.tumble;
  // A bounce ends the flight, exactly as the legacy flag did: the rules engine
  // clears kickDistance and stops allowing a mark.
  if (result.bounced) res.bounced = true;
}

/** Launch a kicked ball from a position toward a target with power 0..1. */
export function launchKick(
  ball: BallState,
  fromX: number,
  fromY: number,
  fromZ: number,
  dirX: number,
  dirZ: number,
  power: number,
  accuracy: number,
  rng: () => number
): void {
  const dist = 8 + power * 52; // 8..60 metres target
  const noise = (1 - accuracy) * 0.16;
  let angleNoise = (rng() - 0.5) * noise * 2;
  const loftNoise = (rng() - 0.5) * noise;
  let spin = (rng() - 0.5) * 1.2;
  // A kick aimed to -z is the reflection of the same kick aimed to +z.
  if (dirZ < 0) {
    angleNoise = -angleNoise;
    spin = -spin;
  }
  const ang = Math.atan2(dirZ, dirX) + angleNoise;
  const loft = 0.22 + power * 0.32 + loftNoise;
  // projectile range solve v = sqrt(g·R / sin(2θ)), with 15% headroom for drag
  const speed = Math.sqrt((dist * GRAVITY) / Math.max(0.35, Math.sin(2 * loft))) * 1.15;
  ball.mode = 'loose';
  ball.holderId = null;
  ball.x = fromX;
  ball.y = fromY;
  ball.z = fromZ;
  ball.vx = Math.cos(ang) * speed * Math.cos(loft);
  ball.vz = Math.sin(ang) * speed * Math.cos(loft);
  ball.vy = speed * Math.sin(loft);
  ball.spin = spin;
}

/** Handball: lower, shorter, faster release. */
export function launchHandball(
  ball: BallState,
  fromX: number,
  fromY: number,
  fromZ: number,
  dirX: number,
  dirZ: number,
  power: number,
  rng: () => number
): void {
  const dist = 4 + power * 16;
  const speed = 7 + power * 15;
  let angleNoise = (rng() - 0.5) * 0.12;
  if (dirZ < 0) angleNoise = -angleNoise;
  const ang = Math.atan2(dirZ, dirX) + angleNoise;
  ball.mode = 'loose';
  ball.holderId = null;
  ball.x = fromX;
  ball.y = fromY;
  ball.z = fromZ;
  ball.vx = Math.cos(ang) * speed * 0.92;
  ball.vz = Math.sin(ang) * speed * 0.92;
  ball.vy = 1.8 + power * 1.6;
  ball.spin = 0;
  void dist;
}

/** Chest height: the height a mark or a chest catch actually happens at. */
export const CATCH_HEIGHT = 1.5;

/**
 * Which prediction the AI aims at (#781 S5).
 *
 * `legacy` is the closed-form parabola with its drag fudge - what every shipped
 * build has used, and what the deterministic fixtures were recorded against.
 * `exact` steps the ball through the real model, so the AI aims at where the ball
 * will actually be.
 *
 * It is off by default because it is not a refactor: aiming at the true drop
 * point moves players, which moves contests. `tests/aerialFixture.spec.ts`
 * records a mark at tick 123 in the aerial-contest replay; under `exact` that
 * contest never produces a mark, because the chaser now goes where the ball is
 * going rather than where the fudge said it would. Which of those is better is a
 * judgement about the game, so it is a switch and a measurement rather than a
 * default someone changed on the way past.
 */
export type DropModel = 'legacy' | 'exact';

let dropModel: DropModel = 'exact';

export function activeDropModel(): DropModel {
  return dropModel;
}

export function setDropModel(model: DropModel): void {
  dropModel = model;
  dropKey = '';
}

interface DropPoint {
  x: number;
  z: number;
  t: number;
}

/* The AI asks this once per ball state, not once per ball: `applyMagnetism` calls
 * it for every player near a high ball, so a frame with six players closing on
 * the same drop is six identical questions. Memoise the last answer on the ball's
 * state - it is a pure function of it, so the cache cannot change an outcome. */
let dropKey = '';
let dropValue: DropPoint = { x: 0, z: 0, t: 0.05 };

const NO_RNG = () => 0.5;

/**
 * Where a loose ball will be when it falls through `targetY` (#781 S5).
 *
 * This used to be the vacuum parabola with a `1 - min(0.18, 0.06t)` drag fudge
 * bolted on - a guess about the same model the ball is stepped with, made by code
 * that could not see it. The AI aimed at the guess, so a long kick was chased to
 * the wrong place by construction.
 *
 * It now integrates a copy of the ball with the real step - whichever model is
 * active - and interpolates the height crossing between two frames, so the
 * prediction is the simulation rather than an approximation of it. The ball
 * itself is untouched: the copy is stepped, never the original.
 */
export function predictDrop(ball: BallState, targetY: number = CATCH_HEIGHT): DropPoint {
  if (dropModel === 'legacy') {
    // The shipped prediction, kept verbatim for as long as it is the default:
    // the vacuum parabola plus a drag fudge, aimed at by every fixture the
    // deterministic baselines record.
    const disc = ball.vy * ball.vy + 2 * GRAVITY * (ball.y - targetY);
    const t = disc >= 0 ? (ball.vy + Math.sqrt(disc)) / GRAVITY : 0.6;
    const dragK = 1 - Math.min(0.18, AIR_DRAG * t);
    return { x: ball.x + ball.vx * t * dragK, z: ball.z + ball.vz * t * dragK, t: Math.max(0.05, t) };
  }
  // The active model belongs in the key: the prediction is stepped through it, so
  // switching models must not hand back an answer computed by the other one.
  const key = `${ballModel}|${ball.x},${ball.y},${ball.z},${ball.vx},${ball.vy},${ball.vz},${ball.spin},${targetY}`;
  if (key === dropKey) return dropValue;
  // Below the target *and coming down* means there is no crossing ahead of it.
  // A ball below the target while still rising is a ball that has just been
  // kicked: the crossing the AI wants is at the top of its arc, not at the boot.
  // Getting this wrong makes every chase run at the kicker for the first second
  // of the flight - the aerial-contest fixture caught it, because it places the
  // contest where this function says the ball will fall.
  if (ball.y <= targetY && ball.vy <= 0) {
    dropKey = key;
    dropValue = { x: ball.x, z: ball.z, t: 0.05 };
    return dropValue;
  }

  const probe: BallState = { ...ball, mode: 'loose', holderId: null };
  let t = 0;
  let prevX = probe.x;
  let prevZ = probe.z;
  let prevY = probe.y;
  while (t < 3.5) {
    prevX = probe.x;
    prevZ = probe.z;
    prevY = probe.y;
    // Direct flight model, not `stepBall`: the prediction must not depend on
    // posts, goal lines or the boundary, none of which the AI is asking about.
    stepFlight(probe, 1 / 60, NO_RNG);
    t += 1 / 60;
    // Descending through the target, not merely below it: a ball climbing out of
    // the kick is still below catching height for the first frames of its flight.
    if (probe.y <= targetY && probe.vy <= 0) {
      const span = prevY - probe.y;
      const frac = span > 1e-6 ? (prevY - targetY) / span : 1;
      dropKey = key;
      dropValue = {
        x: prevX + (probe.x - prevX) * frac,
        z: prevZ + (probe.z - prevZ) * frac,
        t: Math.max(0.05, t - (1 / 60) * (1 - frac)),
      };
      return dropValue;
    }
  }
  dropKey = key;
  dropValue = { x: probe.x, z: probe.z, t };
  return dropValue;
}

/** Where the ball will be over the next `seconds`, untouched. Stops when `at` returns true. */
export function followFlight(ball: BallState, seconds: number, at: (b: Readonly<BallState>, t: number) => boolean): void {
  const probe: BallState = { ...ball, mode: 'loose', holderId: null };
  for (let t = 0; t <= seconds; t += 1 / 60) {
    if (at(probe, t)) return;
    stepFlight(probe, 1 / 60, NO_RNG);
  }
}
