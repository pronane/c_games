import { describe, expect, it } from 'vitest';
import { stepBall } from '../src/sim/ball';
import { stepTumble } from '../src/render/ballReadability';
import {
  AUSSIE_BALL_PARAMS,
  AUSSIE_OVAL_BALL_PARAMS,
  advanceTumble,
  rollingTumbleRate,
} from '../src/sim/sharedBall';
import type { BallState } from '../src/rules/types';

/**
 * #694: the orientation is ball state, not a renderer variable.
 *
 * The renderer used to keep its own tumble angle, and the sim restarted its own from
 * zero on every step. Neither matters while the shipped profile is a sphere - which
 * has no long axis to turn - and both matter the moment it is an oval: restarting the
 * tumble every step restarts the drag area and the peel every frame, and a renderer
 * with its own copy is drawing a lookalike rather than the simulated ball.
 *
 * So these tests hold three things: the simulation carries the angle, the oval profile
 * actually advances it from the distance travelled, and the drawn angle is the
 * simulated one whenever the simulation has one.
 */
const DT = 1 / 60;
const TICK = Math.fround(DT);

function looseBall(over: Partial<BallState> = {}): BallState {
  return {
    x: 0, y: 1.0, z: 0,
    vx: 20, vy: 0, vz: 0,
    spin: 0, tumble: 0,
    mode: 'loose', holderId: null, kickedById: null,
    kickedFromX: 0, kickedFromZ: 0, kickDistance: 0, kickedAt: 0,
    touched: false, bounced: false, lastDisposal: 'none', handballedById: null,
    ...over,
  };
}

describe('the tumble is carried on the ball state (#694)', () => {
  it('survives a step instead of being reset to zero', () => {
    // The shipped profile is a sphere: the model does not turn it, but it must not
    // throw the angle away either, or an oval fitted later would start from zero
    // every frame.
    const ball = looseBall({ tumble: 1.234 });
    const before = Math.fround(1.234);
    stepBall(ball, DT, () => 0.5);
    expect(ball.tumble).toBe(before);
    expect(AUSSIE_BALL_PARAMS.axisRatio).toBe(1);
  });

  it('advances on the oval profile by the distance the model says it travelled', () => {
    const ball = looseBall();
    const horizontalSpeed = 20;
    stepBall(ball, DT, () => 0.5, AUSSIE_OVAL_BALL_PARAMS);
    expect(ball.tumble).toBe(advanceTumble(0, AUSSIE_OVAL_BALL_PARAMS.tumbleRate, horizontalSpeed, TICK));
    expect(ball.tumble).toBeGreaterThan(0);
  });

  it('keeps turning across steps rather than starting over each one', () => {
    // The failure this guards: a step that rebuilt the state with `tumble: 0` gives
    // the same angle on every frame - a ball that looks like it is spinning in the
    // capture and is not moving in the model.
    const one = looseBall();
    stepBall(one, DT, () => 0.5, AUSSIE_OVAL_BALL_PARAMS);
    const two = looseBall();
    stepBall(two, DT, () => 0.5, AUSSIE_OVAL_BALL_PARAMS);
    stepBall(two, DT, () => 0.5, AUSSIE_OVAL_BALL_PARAMS);
    expect(two.tumble).toBeGreaterThan(one.tumble * 1.5);
  });

  it('does not turn a ball the model calls a sphere', () => {
    const ball = looseBall();
    stepBall(ball, DT, () => 0.5, AUSSIE_BALL_PARAMS);
    expect(ball.tumble).toBe(0);
  });
});

describe('the drawn angle is the simulated one (#694)', () => {
  it('hands the renderer the simulation angle for an oval in flight', () => {
    const ball = looseBall();
    stepBall(ball, DT, () => 0.5, AUSSIE_OVAL_BALL_PARAMS);
    expect(stepTumble(0, ball, DT, AUSSIE_OVAL_BALL_PARAMS)).toBe(ball.tumble);
    // ... and it stays exact over a flight rather than drifting with the frame rate.
    for (let i = 0; i < 30; i++) stepBall(ball, DT, () => 0.5, AUSSIE_OVAL_BALL_PARAMS);
    expect(stepTumble(0, ball, DT, AUSSIE_OVAL_BALL_PARAMS)).toBe(ball.tumble);
  });

  it('integrates for a sphere, which is what draws today', () => {
    const ball = looseBall({ vx: 20, vz: 0 });
    const expected = advanceTumble(0, AUSSIE_OVAL_BALL_PARAMS.tumbleRate, 20, DT);
    expect(stepTumble(0, ball, DT, AUSSIE_BALL_PARAMS)).toBe(expected);
  });

  it('rolls a grounded ball at the rate rolling without slipping means', () => {
    const ball = looseBall({ y: 0.15, vx: 3, vy: 0 });
    const rollRate = rollingTumbleRate(AUSSIE_OVAL_BALL_PARAMS.radius);
    expect(stepTumble(0, ball, DT)).toBe(advanceTumble(0, -rollRate, 3, DT));
    // Rolling is renderer-side on purpose: the shared model does not advance the
    // tumble on the ground, and this is the gap that keeps the ball moving on turf.
    expect(stepTumble(0, ball, DT, AUSSIE_OVAL_BALL_PARAMS)).toBe(advanceTumble(0, -rollRate, 3, DT));
  });

  it('holds a still ball still', () => {
    const ball = looseBall({ y: 0.15, vx: 0, vy: 0, vz: 0 });
    expect(stepTumble(0.7, ball, DT)).toBe(0.7);
  });
});
