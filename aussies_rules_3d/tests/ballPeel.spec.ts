import { afterEach, describe, expect, it } from 'vitest';
import { MatchSim, emptyHumanIntent } from '../src/sim/match';
import { AFL_SETTINGS } from '../src/rules/types';
import { BALL_PROFILES, activeBallParams, setBallParams, stepBall } from '../src/sim/ball';
import { stepTumble } from '../src/render/ballReadability';
import {
  AUSSIE_BALL_PARAMS, AUSSIE_OVAL_BALL_PARAMS,
} from '../src/sim/sharedBall';
import { PEEL_TUMBLE, isBallFixture, setupBallPeelFixture } from '../src/sim/captureScenario';
import type { BallState } from '../src/rules/types';

/**
 * #694: the peel is modelled and nothing showed it.
 *
 * A Sherrin landing on its point catches a shoulder and deflects by
 * `phi = point_bounce * sin(2*tumble)` - at most 0.30 rad, nothing for a flat or a
 * nose-first landing. A sphere has no point, so the shipped profile never peels: the
 * only way to photograph it is to ask for the oval profile in a capture and drop the
 * ball at an angle. These tests hold the three pieces of that: the shipped default
 * does not move, the fixture drops at the maximum-peel angle, and the game path
 * actually deflects by the model's formula.
 */
const DT = 1 / 60;

// setBallParams is a capture-only door but it is process-wide, so every test that walks
// through it puts the shipped profile back.
afterEach(() => setBallParams(AUSSIE_BALL_PARAMS));

function ballAtContact(tumble: number): BallState {
  // Just above the ground so the first step is the contact step, and the peel is
  // computed from the tumble we set rather than one advanced by a long flight.
  return {
    x: 0, y: AUSSIE_OVAL_BALL_PARAMS.radius + 1e-3, z: 0,
    vx: 5, vy: -1.5, vz: 0,
    spin: 0, tumble,
    mode: 'loose', holderId: null, kickedById: null,
    kickedFromX: 0, kickedFromZ: 0, kickDistance: 0, kickedAt: 0,
    touched: false, bounced: false, lastDisposal: 'none', handballedById: null,
  };
}

describe('the shipped ball does not change (#694)', () => {
  it('still steps with the sphere profile by default', () => {
    expect(activeBallParams()).toBe(AUSSIE_BALL_PARAMS);
    expect(activeBallParams().axisRatio).toBe(1);
  });
});

describe('the peel fixture (#694)', () => {
  it('is only reachable by name', () => {
    expect(isBallFixture('ball-peel')).toBe(true);
    expect(isBallFixture('match')).toBe(false);
    expect(isBallFixture('aerial-contest')).toBe(false);
  });

  it('drops the ball on its point where the peel is strongest', () => {
    const sim = new MatchSim({ ...AFL_SETTINGS, seed: 42 });
    sim.start();
    setupBallPeelFixture(sim);
    const ball = sim.state.ball;
    expect(ball.mode).toBe('loose');
    expect(ball.tumble).toBeCloseTo(PEEL_TUMBLE, 6);
    // sin(2 * pi/4) = 1: the model's maximum catch on a shoulder.
    expect(Math.sin(2 * ball.tumble)).toBeCloseTo(1, 5);
    expect(ball.vy).toBeLessThan(0);
    // Nobody is anywhere near it, so the flight is the ball's own.
    for (const p of sim.state.players) expect(Math.hypot(p.x - ball.x, p.z - ball.z)).toBeGreaterThan(50);
  });
});

describe('the peel deflects a point landing (#694)', () => {
  const step = (tumble: number) => {
    const ball = ballAtContact(tumble);
    const before = { vx: ball.vx, vy: ball.vy };
    stepBall(ball, DT, () => 0.5, AUSSIE_OVAL_BALL_PARAMS);
    return { before, after: { vx: ball.vx, vy: ball.vy } };
  };

  it('turns rebound into a sideways push, and the shoulder it lands on sets the sign', () => {
    const flat = step(0);                        // sin(2 * 0) = 0: no peel
    const noseFirst = step(Math.PI / 2);         // sin(pi) = 0: no peel either
    const leftShoulder = step(PEEL_TUMBLE);      // sin(pi/2) = +1: the maximum
    const rightShoulder = step((3 * Math.PI) / 4); // sin(3pi/2) = -1: mirrored
    // A point landing rebounds less than a flat one - 0.7495 against 0.7807 m/s
    // measured - because part of the rebound goes into the peel.
    expect(leftShoulder.after.vy).toBeLessThan(flat.after.vy);
    expect(rightShoulder.after.vy).toBeCloseTo(leftShoulder.after.vy, 6);
    // Nose-first is the other zero of sin(2 * tumble), so it is a flat landing.
    expect(noseFirst.after.vy).toBeCloseTo(flat.after.vy, 6);
    // The peel is signed: the two shoulders push the ball opposite ways along its
    // travel, which is what a viewer should be able to see in the capture.
    expect(leftShoulder.after.vx).toBeGreaterThan(flat.after.vx);
    expect(flat.after.vx).toBeGreaterThan(rightShoulder.after.vx);
  });

  it('gives the same answer for the same landing', () => {
    expect(step(PEEL_TUMBLE).after).toEqual(step(PEEL_TUMBLE).after);
  });

  it('never peels a sphere, whatever its tumble says', () => {
    const a = ballAtContact(PEEL_TUMBLE);
    const b = ballAtContact(PEEL_TUMBLE);
    stepBall(a, DT, () => 0.5, AUSSIE_BALL_PARAMS);
    b.tumble = 0;
    stepBall(b, DT, () => 0.5, AUSSIE_BALL_PARAMS);
    expect(a.vx).toBe(b.vx);
    expect(a.vy).toBe(b.vy);
  });
});

describe('the fixture lands on a shoulder through the real simulation (#694)', () => {
  it('bounces once, within a second, at an angle the model peels', () => {
    setBallParams(BALL_PROFILES.oval);
    const sim = new MatchSim({ ...AFL_SETTINGS, seed: 42 });
    sim.start();
    setupBallPeelFixture(sim);
    let previous = sim.state.ball.vy;
    let contact = -1;
    for (let tick = 0; tick < 60; tick++) {
      sim.update(DT, emptyHumanIntent());
      const ball = sim.state.ball;
      if (previous < 0 && ball.vy >= 0) { contact = tick; break; }
      previous = ball.vy;
    }
    expect(contact).toBeGreaterThanOrEqual(0);
    expect(contact).toBeLessThan(60);
    const ball = sim.state.ball;
    // The drop angle is the model's maximum, but the tumble keeps advancing in flight:
    // what matters for the capture is that it arrives on a shoulder, not on its nose.
    expect(Math.abs(Math.sin(2 * ball.tumble))).toBeGreaterThan(0.3);
    // And it is still a loose ball with nobody near it, i.e. the frame shows a football.
    expect(ball.mode).toBe('loose');
  });
});

describe('the drawn ball follows the profile the simulation is stepping with (#694)', () => {
  const inFlight = { y: 1.2, vx: 6, vz: 0, tumble: 2.4 };
  it('draws the simulated angle when the oval is active, and integrates when it is not', () => {
    // Shipped: a sphere, so the renderer integrates a lookalike spin of its own.
    const integrated = stepTumble(0.5, inFlight, DT, activeBallParams());
    expect(integrated).not.toBe(inFlight.tumble);
    // Oval: the simulation owns the angle, and the drawn angle is that angle.
    setBallParams(BALL_PROFILES.oval);
    expect(stepTumble(0.5, inFlight, DT)).toBe(inFlight.tumble);
  });
});
