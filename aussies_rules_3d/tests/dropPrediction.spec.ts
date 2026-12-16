/**
 * The AI's drop point is the simulation, not a guess (#781 S5).
 *
 * `predictDrop` used to be the vacuum parabola with a `1 - min(0.18, 0.06t)`
 * drag fudge, computed by code that could not see the ball model. This holds the
 * replacement to the standard that matters: the point the AI aims at is where the
 * ball actually crosses chest height, measured by integrating the same model at a
 * much finer step.
 */
import { describe, expect, it } from 'vitest';
import {
  activeDropModel,
  CATCH_HEIGHT,
  predictDrop,
  setBallModel,
  setDropModel,
  stepBall,
} from '../src/sim/ball';
import { BallState } from '../src/rules/types';

const FINE = 1 / 600;

function makeBall(over: Partial<BallState> = {}): BallState {
  return {
    x: 0, y: 1.0, z: 0, vx: 0, vy: 0, vz: 0, spin: 0, tumble: 0, mode: 'loose', holderId: null,
    kickedById: 1, kickedFromX: 0, kickedFromZ: 0, kickDistance: 0, kickedAt: 0,
    touched: false, bounced: false, lastDisposal: 'kick', handballedById: null,
    ...over,
  };
}

/** Where the ball really crosses `height`, integrated finely, by interpolation. */
function trueCrossing(ball: BallState, height = CATCH_HEIGHT): { x: number; z: number; t: number } {
  const probe: BallState = { ...ball };
  let t = 0;
  for (let i = 0; i < 2400; i++) {
    const px = probe.x, py = probe.y, pz = probe.z;
    stepBall(probe, FINE, () => 0.5);
    t += FINE;
    // Descending through `height`: a ball that has just been kicked starts below
    // catching height and climbs, and that is not a crossing.
    if (probe.y <= height && probe.vy <= 0) {
      const span = py - probe.y;
      const frac = span > 1e-6 ? (py - height) / span : 1;
      return { x: px + (probe.x - px) * frac, z: pz + (probe.z - pz) * frac, t };
    }
    if (probe.mode !== 'loose' || t > 5) break;
  }
  return { x: probe.x, z: probe.z, t };
}

describe('drop prediction (#781 S5)', () => {
  it('ships the exact prediction: the AI aims at the ball, not at a fudge', () => {
    // Decided 2026-11-29. The cost was measured and accepted: aiming at the true
    // drop point moves players, and the recorded aerial-contest replay no longer
    // produces a mark at tick 123 (the chaser goes where the ball is going).
    expect(activeDropModel()).toBe('exact');
    const ball = makeBall({ x: 0, y: 8, z: 0, vx: 20, vy: 6, vz: 0 });
    const truth = trueCrossing(ball);
    expect(Math.hypot(predictDrop(ball).x - truth.x, predictDrop(ball).z - truth.z)).toBeLessThan(0.25);
  });

  it('keeps the old closed form reachable, because it is the thing being beaten', () => {
    // The switch still works in both directions, so the comparison below stays
    // honest and a rollback is one call rather than a revert.
    setDropModel('legacy');
    const ball = makeBall({ x: 0, y: 8, z: 0, vx: 20, vy: 6, vz: 0 });
    const t = (ball.vy + Math.sqrt(ball.vy * ball.vy + 2 * 9.81 * (ball.y - CATCH_HEIGHT))) / 9.81;
    const dragK = 1 - Math.min(0.18, 0.06 * t);
    expect(predictDrop(ball)).toEqual({ x: ball.x + ball.vx * t * dragK, z: ball.z + ball.vz * t * dragK, t });
    setDropModel('exact');
  });

  it('lands on the point the ball actually reaches', () => {
    setDropModel('exact');
    // A long kick, a short chip, a spinning punt and a lob: the shapes the AI
    // actually has to chase.
    const cases: Array<[string, BallState]> = [
      ['long kick', makeBall({ x: 40, y: 9, z: 12, vx: 18, vy: 4, vz: 6 })],
      ['short chip', makeBall({ x: 20, y: 3, z: 5, vx: 7, vy: 5, vz: 2 })],
      ['spinning punt', makeBall({ x: 0, y: 8, z: 0, vx: 16, vy: 6, vz: 0, spin: 2.2 })],
      ['high lob', makeBall({ x: 10, y: 14, z: 30, vx: 3, vy: -1, vz: 4 })],
    ];
    for (const [name, ball] of cases) {
      const predicted = predictDrop(ball);
      const truth = trueCrossing(ball);
      const error = Math.hypot(predicted.x - truth.x, predicted.z - truth.z);
      expect(error, `${name}: prediction is ${error.toFixed(2)} m from the real crossing`).toBeLessThan(0.25);
      expect(Math.abs(predicted.t - truth.t)).toBeLessThan(0.05);
    }
  });

  it('beats the vacuum-plus-fudge it replaces by an order of magnitude', () => {
    setDropModel('exact');
    // The old formula, kept here as the thing the test is guarding against.
    const ball = makeBall({ x: 0, y: 8, z: 0, vx: 20, vy: 6, vz: 0 });
    const t = (ball.vy + Math.sqrt(ball.vy * ball.vy + 2 * 9.81 * (ball.y - CATCH_HEIGHT))) / 9.81;
    const dragK = 1 - Math.min(0.18, 0.06 * t);
    const fudge = { x: ball.x + ball.vx * t * dragK, z: ball.z + ball.vz * t * dragK };
    const truth = trueCrossing(ball);
    const predicted = predictDrop(ball);
    const oldError = Math.hypot(fudge.x - truth.x, fudge.z - truth.z);
    const newError = Math.hypot(predicted.x - truth.x, predicted.z - truth.z);
    expect(oldError).toBeGreaterThan(1.5);
    expect(newError).toBeLessThan(oldError / 10);
  });

  it('gives the descending crossing, not the rising one', () => {
    setDropModel('exact');
    const rising = makeBall({ x: 0, y: 3, z: 0, vx: 0, vy: 6, vz: 0 });
    // Rising at 6 m/s from 3 m, the ball goes up to ~4.8 m and comes back down;
    // the rising crossing of 1.5 m never happens, and the descending one is late.
    const drop = predictDrop(rising);
    expect(drop.t).toBeGreaterThan(0.8);
    const truth = trueCrossing(rising);
    expect(Math.abs(drop.x - truth.x)).toBeLessThan(0.25);
  });

  it('predicts the far crossing for a ball that has just been kicked', () => {
    // The ball leaves the boot below catching height and still climbing. Calling
    // that "it is dropping here" makes every chase run at the kicker for the first
    // second of the flight; the aerial-contest fixture caught it, because it places
    // the contest where this function says the ball will fall.
    setDropModel('exact');
    const rising = makeBall({ x: -28, y: 1.1, z: 0, vx: 24, vy: 11, vz: 0 });
    const drop = predictDrop(rising);
    expect(drop.x).toBeGreaterThan(10);          // tens of metres downfield, not at the boot
    const truth = trueCrossing(rising);
    expect(Math.hypot(drop.x - truth.x, drop.z - truth.z)).toBeLessThan(0.25);
    expect(Math.abs(drop.t - truth.t)).toBeLessThan(0.05);
  });

  it('answers a ball that is already at catching height immediately', () => {
    setDropModel('exact');
    const low = makeBall({ x: 5, y: 1.2, z: 6, vx: 2, vy: -1, vz: 0 });
    const drop = predictDrop(low);
    expect(drop).toEqual({ x: 5, z: 6, t: 0.05 });
  });

  it('is a pure function of the ball state, cache or not', () => {
    setDropModel('exact');
    const a = makeBall({ x: 1, y: 6, z: 2, vx: 11, vy: 3, vz: 1 });
    const b = makeBall({ x: 33, y: 4, z: 9, vx: -4, vy: 2, vz: 7 });
    const first = predictDrop(a);
    predictDrop(b);           // evicts the cached answer for a
    const again = predictDrop(a);
    expect(again).toEqual(first);
    expect(predictDrop(a)).toEqual(first);   // and the cached answer agrees
    // Two different balls must not share an answer.
    expect(predictDrop(b)).not.toEqual(first);
  });

  it('predicts the model that is actually running, not a fixed one', () => {
    // Whichever integrator ships, the drop point has to be its drop point: the
    // prediction is stepped through the same dispatch as the ball.
    setDropModel('legacy');
    const ball = makeBall({ x: 0, y: 9, z: 0, vx: 19, vy: 5, vz: 3, spin: 1.5 });
    const legacyDrop = predictDrop(ball);
    setDropModel('exact');
    setBallModel('shared');
    try {
      const sharedDrop = predictDrop(ball);
      const truth = trueCrossing(ball);   // also stepped with the shared model now
      expect(Math.hypot(sharedDrop.x - truth.x, sharedDrop.z - truth.z)).toBeLessThan(0.25);
      // The two models disagree about the drop point, which is the point of the
      // switch in S3; the prediction follows whichever is active.
      expect(sharedDrop).not.toEqual(legacyDrop);
    } finally {
      setBallModel('legacy');
      setDropModel('legacy');
    }
  });

  it('does not touch the ball it was asked about', () => {
    setDropModel('exact');
    const ball = makeBall({ x: 3, y: 7, z: 4, vx: 14, vy: 5, vz: -2, spin: 1.1 });
    const snapshot = { ...ball };
    predictDrop(ball);
    expect(ball).toEqual(snapshot);
  });
});
