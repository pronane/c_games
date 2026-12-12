/**
 * The browser implementation of the shared ball model reproduces the C (#781 S3).
 *
 * `shared/sports_core/contracts/ball_physics_vectors.json` is written by the C
 * tests from `ball_physics.c`. `shared/sports_core/tests/test_ball_physics_vectors.py`
 * already proves a second implementation can match it exactly; this proves a
 * third one can, in the language the Aussie game actually runs.
 *
 * Every frame of every case must match to the last bit. No epsilon: if this
 * needs one, the claim in BALL_PHYSICS.md that the model is language-agnostic
 * is not true yet.
 */
import { readFileSync } from 'node:fs';
import { describe, expect, it } from 'vitest';
import {
  AUSSIE_BALL_PARAMS,
  AUSSIE_OVAL_BALL_PARAMS,
  SPORTS_BALL_MODEL_VERSION,
  SportsBallParams,
  SportsBallState,
  advanceTumble,
  sportsBallStep,
} from '../src/sim/sharedBall';

const VECTORS = new URL('../../shared/sports_core/contracts/ball_physics_vectors.json', import.meta.url);
const HEADER = new URL('../../shared/sports_core/ball_physics.h', import.meta.url);

interface VectorCase {
  name: string;
  surface: number;
  dt: number;
  rng01: number;
  steps: number;
  params: Record<string, number>;
  initial: number[];
  frames: number[][];
}

interface VectorFile {
  model_version: number;
  note: string;
  cases: VectorCase[];
}

const vectors: VectorFile = JSON.parse(readFileSync(VECTORS, 'utf8'));

function paramsFrom(data: Record<string, number>): SportsBallParams {
  const f = Math.fround;
  return {
    gravity: f(data.gravity),
    radius: f(data.radius),
    dragLinear: f(data.drag_linear),
    dragQuadratic: f(data.drag_quadratic),
    magnus: f(data.magnus),
    magnusSpeedGain: f(data.magnus_speed_gain),
    magnusAltitudeMin: f(data.magnus_altitude_min),
    spinDecay: f(data.spin_decay),
    rollDrag: f(data.roll_drag),
    restitution: [f(data.restitution_grass), f(data.restitution_hard)],
    friction: [f(data.friction_grass), f(data.friction_hard)],
    spinBounce: f(data.spin_bounce),
    bounceVariation: f(data.bounce_variation),
    minBounceSpeed: f(data.min_bounce_speed),
    axisRatio: f(data.axis_ratio ?? 1),
    tumbleRate: f(data.tumble_rate ?? 0),
    pointBounce: f(data.point_bounce ?? 0),
  };
}

function stateFrom(initial: number[]): SportsBallState {
  const f = Math.fround;
  return {
    x: f(initial[0]),
    y: f(initial[1]),
    z: f(initial[2]),
    vx: f(initial[3]),
    vy: f(initial[4]),
    vz: f(initial[5]),
    spin: f(initial[6]),
    inFlight: initial[7] !== 0,
    tumble: f(initial[8] ?? 0),
  };
}

function snapshot(ball: SportsBallState, bounced: boolean, landed: boolean): number[] {
  // Nine state values since #694: the eighth is the orientation.
  return [ball.x, ball.y, ball.z, ball.vx, ball.vy, ball.vz, ball.spin,
    ball.inFlight ? 1 : 0, ball.tumble, bounced ? 1 : 0, landed ? 1 : 0];
}

describe('shared ball model in TypeScript (#781 S3)', () => {
  it('carries the model version the header declares', () => {
    const header = readFileSync(HEADER, 'utf8');
    const declared = /#define SPORTS_BALL_MODEL_VERSION (\d+)u/.exec(header);
    expect(declared, 'the header must define the model version').not.toBeNull();
    expect(Number(declared![1])).toBe(SPORTS_BALL_MODEL_VERSION);
    expect(vectors.model_version).toBe(SPORTS_BALL_MODEL_VERSION);
  });

  it('reproduces every recorded frame exactly', () => {
    expect(vectors.cases.length).toBeGreaterThanOrEqual(15);
    const divergences: string[] = [];
    for (const testCase of vectors.cases) {
      const params = paramsFrom(testCase.params);
      const ball = stateFrom(testCase.initial);
      expect(testCase.frames.length).toBe(testCase.steps);
      testCase.frames.forEach((frame, index) => {
        const result = sportsBallStep(ball, params, testCase.surface,
          Math.fround(testCase.dt), Math.fround(testCase.rng01));
        const got = snapshot(ball, result.bounced, result.landed);
        // everything but the two flags is a binary32
        const want = frame.map((value, i) => (i === 7 || i >= 9 ? Math.round(value) : Math.fround(value)));
        if (got.some((value, i) => value !== want[i])) {
          divergences.push(`${testCase.name} frame ${index}: got ${got.join(', ')} want ${want.join(', ')}`);
        }
      });
    }
    expect(divergences.slice(0, 3)).toEqual([]);
  });

  it('exercises linear drag, quadratic drag, spin and both Magnus models', () => {
    const cases = vectors.cases;
    expect(cases.some((c) => c.params.drag_quadratic > 0)).toBe(true);
    expect(cases.some((c) => c.params.drag_linear > 0)).toBe(true);
    expect(cases.some((c) => c.params.magnus_speed_gain > 0)).toBe(true);
    expect(cases.some((c) => c.params.magnus_speed_gain === 0)).toBe(true);
    expect(cases.some((c) => c.frames.some((frame) => frame[6] !== 0))).toBe(true);
  });

  it('flies the oval when, and only when, the profile says it is one', () => {
    const cases = vectors.cases;
    const spheres = cases.filter((c) => (c.params.axis_ratio ?? 1) <= 1);
    // Every ball that shipped before #694 is a sphere and stays one: the recorded
    // tumble column is exactly zero, which is what "bit-for-bit unchanged" means.
    for (const testCase of spheres) {
      for (const frame of testCase.frames) expect(frame[8]).toBe(0);
    }
    // and the oval cases actually tumble and actually peel
    expect(cases.some((c) => (c.params.axis_ratio ?? 1) > 1 && (c.params.tumble_rate ?? 0) > 0)).toBe(true);
    expect(cases.some((c) => (c.params.point_bounce ?? 0) > 0)).toBe(true);
  });

  it('advances the drawn orientation with the same rule as the model (#694)', () => {
    // The renderer calls `advanceTumble()` so a drawn oval turns once per so many
    // metres rather than once per so many frames. That is only honest if the
    // helper is the model's step 1a, so this recomputes every recorded tumble
    // column from the helper alone.
    const f = Math.fround;
    const divergences: string[] = [];
    for (const testCase of vectors.cases) {
      const rate = f(testCase.params.tumble_rate ?? 0);
      if (rate === 0) continue;
      const dt = f(testCase.dt);
      let tumble = f(testCase.initial[8] ?? 0);
      testCase.frames.forEach((frame, index) => {
        // the state the step started from, and its horizontal speed in binary32
        const pre = index === 0 ? testCase.initial : testCase.frames[index - 1];
        const hs = f(Math.sqrt(f(f(f(pre[3] * pre[3])) + f(f(pre[5] * pre[5])))));
        tumble = advanceTumble(tumble, rate, hs, dt);
        const want = f(frame[8]);
        if (tumble !== want) {
          divergences.push(`${testCase.name} frame ${index}: ${tumble} vs ${want}`);
        }
      });
    }
    expect(divergences.slice(0, 3)).toEqual([]);
  });

  it('uses the real Sherrin dimensions for the oval profile', () => {
    // A Sherrin is about 280 mm long and 175 mm wide.
    expect(AUSSIE_OVAL_BALL_PARAMS.radius).toBe(Math.fround(0.0875));
    expect(AUSSIE_OVAL_BALL_PARAMS.axisRatio).toBe(Math.fround(1.6));
    expect(AUSSIE_OVAL_BALL_PARAMS.tumbleRate).toBe(Math.fround(1.4));
    expect(AUSSIE_OVAL_BALL_PARAMS.pointBounce).toBe(Math.fround(0.3));
    // Shipped game's ball is now the oval (flipped in #694 follow-up).
    expect(AUSSIE_BALL_PARAMS.axisRatio).toBe(Math.fround(1.6));
    expect(AUSSIE_BALL_PARAMS.radius).toBe(Math.fround(0.0875));
  });

  it('ships the oval ball as a parameter set, not as constants in the step', () => {
    // The translation target: what aussies_rules_3d/src/sim/ball.ts shipped.
    expect(AUSSIE_BALL_PARAMS.dragLinear).toBe(Math.fround(0.06));
    expect(AUSSIE_BALL_PARAMS.dragQuadratic).toBe(0);
    expect(AUSSIE_BALL_PARAMS.restitution[0]).toBe(Math.fround(0.52));
    expect(AUSSIE_BALL_PARAMS.friction[0]).toBe(Math.fround(0.8));
    expect(AUSSIE_BALL_PARAMS.rollDrag).toBe(Math.fround(1.4));
    expect(AUSSIE_BALL_PARAMS.bounceVariation).toBe(Math.fround(0.15));
  });

  it('stays in flight, bounces and comes to rest on the ground, like the C', () => {
    const ball: SportsBallState = {
      x: 0, y: 2, z: 0,
      vx: Math.fround(20), vy: Math.fround(6), vz: 0,
      spin: 0, inFlight: true, tumble: 0,
    };
    let bounces = 0;
    for (let i = 0; i < 600; i++) {
      if (sportsBallStep(ball, AUSSIE_BALL_PARAMS, 0, Math.fround(1 / 60), 0.5).bounced) {
        bounces++;
      }
    }
    expect(bounces).toBeGreaterThanOrEqual(2);
    expect(ball.inFlight).toBe(false);
    expect(ball.y).toBeCloseTo(AUSSIE_BALL_PARAMS.radius, 5);
    expect(Math.hypot(ball.vx, ball.vz)).toBeLessThan(1);
  });
});
