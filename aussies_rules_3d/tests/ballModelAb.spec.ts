/**
 * What switching the Aussie ball to the shared model would change (#781 S3).
 *
 * The shared model is in `src/sim/sharedBall.ts` and reproduces the C vectors
 * exactly, so "is it the same model" is settled. This file answers the other
 * question, the one that decides whether it ships: what does it do to the game?
 *
 * The two integrators differ by construction, not by accident:
 *   - average of pre- and post-impulse velocity instead of explicit Euler,
 *   - the ground contact solved analytically inside the step instead of at the
 *     frame boundary,
 *   - spin curving perpendicular to travel instead of always towards +z.
 * Over a long kick that moves where the ball comes to rest by a few metres, so
 * the switch was a gameplay decision and this file is the evidence it was made
 * on. It is the shipped integrator as of 2026-11-29.
 */
import { describe, expect, it } from 'vitest';
import { activeBallModel, launchHandball, launchKick, setBallModel, stepBall } from '../src/sim/ball';
import { BallState } from '../src/rules/types';

const DT = 1 / 60;

function makeBall(over: Partial<BallState> = {}): BallState {
  return {
    x: 0,
    y: 1.0,
    z: 0,
    vx: 0,
    vy: 0,
    vz: 0,
    spin: 0,
    tumble: 0,
    mode: 'loose',
    holderId: null,
    kickedById: 1,
    kickedFromX: 0,
    kickedFromZ: 0,
    kickDistance: 0,
    kickedAt: 0,
    touched: false,
    bounced: false,
    lastDisposal: 'kick',
    handballedById: null,
    ...over,
  };
}

/** A reproducible uniform stream, so both models see the same numbers. */
function stream(seed: number): () => number {
  let state = seed;
  return () => {
    state = (state * 1103515245 + 12345) % 2147483648;
    return state / 2147483648;
  };
}

interface Outcome {
  /** Straight-line distance to the first ground contact: flight only. */
  firstTouch: number;
  /** Distance to where the ball finally stops: flight plus everything after. */
  land: number;
  apex: number;
  bounces: number;
  ticks: number;
  atRest: boolean;
}

function run(kind: 'kick' | 'handball', power: number, model: 'legacy' | 'shared'): Outcome {
  setBallModel(model);
  const rng = stream(7);
  const ball = makeBall();
  if (kind === 'kick') {
    launchKick(ball, 0, 1.0, 0, 1, 0.15, power, 0.9, rng);
  } else {
    launchHandball(ball, 0, 1.0, 0, 1, 0, power, rng);
  }
  const startX = ball.x;
  const startZ = ball.z;
  let bounces = 0;
  let apex = ball.y;
  let ticks = 0;
  let firstTouch: number | null = null;
  for (let i = 0; i < 900; i++) {
    const res = stepBall(ball, DT, rng);
    ticks = i + 1;
    if (res.bounced) bounces++;
    apex = Math.max(apex, ball.y);
    if (firstTouch === null && ball.y <= 0.151) {
      firstTouch = Math.hypot(ball.x - startX, ball.z - startZ);
    }
    if (i > 30 && Math.hypot(ball.vx, ball.vz) < 0.05) break;
  }
  return {
    firstTouch: firstTouch ?? Math.hypot(ball.x - startX, ball.z - startZ),
    land: Math.hypot(ball.x - startX, ball.z - startZ),
    apex,
    bounces,
    ticks,
    atRest: Math.hypot(ball.vx, ball.vz) < 0.05,
  };
}

describe('Aussie ball model A/B: shipped integrator vs the shared one (#781 S3)', () => {
  it('ships the shared model, and can still be put back', () => {
    // Decided 2026-11-29 (see BALL_PHYSICS.md S3). The old integrator stays
    // reachable so the A/B below keeps measuring two live paths rather than a
    // path and a memory.
    expect(activeBallModel()).toBe('shared');
    setBallModel('legacy');
    expect(activeBallModel()).toBe('legacy');
    setBallModel('shared');
  });

  it('lands within metres of where the shipped model lands, and reports it', () => {
    const rows: string[] = [];
    const powers = [0.2, 0.4, 0.6, 0.8, 1.0];
    for (const kind of ['kick', 'handball'] as const) {
      for (const power of powers) {
        const legacy = run(kind, power, 'legacy');
        const shared = run(kind, power, 'shared');
        rows.push(
          `${kind} ${power.toFixed(1)}  legacy first ${legacy.firstTouch.toFixed(2)}m apex ${legacy.apex.toFixed(2)}m ` +
          `rest ${legacy.land.toFixed(2)}m flags ${legacy.bounces}  |  shared first ${shared.firstTouch.toFixed(2)}m ` +
          `apex ${shared.apex.toFixed(2)}m rest ${shared.land.toFixed(2)}m bounces ${shared.bounces}  |  ` +
          `dFirst ${(shared.firstTouch - legacy.firstTouch).toFixed(2)}m dRest ${(shared.land - legacy.land).toFixed(2)}m`,
        );
        // The apex is the clean comparison: no bounce or rolling differences in
        // it, just two integrators of the same equations. Measured maximum 0.12 m.
        expect(Math.abs(shared.apex - legacy.apex)).toBeLessThan(0.6);
        // Flight alone: where the ball first touches the ground. Measured at
        // most 0.36 m over these kicks - the two integrators are solving the
        // same equations, and the flight is not what is being argued about.
        expect(Math.abs(shared.firstTouch - legacy.firstTouch)).toBeLessThan(1);
        if (kind === 'kick') {
          // Where it ends up is a different matter: the whole distance between
          // first touch and rest is the ground behaviour below.
          expect(Math.abs(shared.land - legacy.land)).toBeLessThan(6);
        } else {
          // Handballs are dominated by what happens after they land, which is
          // the defect described two tests below: measured around 1.3x.
          expect(shared.land / legacy.land).toBeGreaterThan(1.15);
          expect(shared.land / legacy.land).toBeLessThan(1.45);
        }
        expect(shared.atRest).toBe(true);
      }
    }
    for (const row of rows) console.log(row);
    setBallModel('legacy');
  });

  it('stops calling every resting frame a bounce', () => {
    // The shipped integrator sets `bounced` whenever the ball is on the ground
    // with downward velocity, which is true on every frame it spends rolling.
    // The rules engine turns that flag into onBallBounced() -> kickDistance = 0,
    // so the defect is invisible but real. The shared step distinguishes a
    // bounce from coming to rest.
    const legacy = run('kick', 1.0, 'legacy');
    const shared = run('kick', 1.0, 'shared');
    expect(legacy.bounces).toBeGreaterThan(20);
    expect(shared.bounces).toBeLessThanOrEqual(8);
    expect(shared.bounces).toBeGreaterThanOrEqual(1);
    setBallModel('legacy');
  });

  it('rolls, instead of stopping dead, once the ball is on the ground', () => {
    // The shipped integrator's ground bounce fires on every frame the ball
    // spends on the ground - gravity puts vy below zero each frame - so it
    // multiplies vx and vz by GROUND_FRICTION 0.8 per frame. The rolling branch
    // underneath it is unreachable for any ball that has already landed. A ball
    // rolling at 10 m/s therefore stops in 14 frames (0.23 s).
    const decay = (model: 'legacy' | 'shared') => {
      setBallModel(model);
      const ball = makeBall({ x: 0, y: 0.15, z: 0, vx: 10, vy: 0, vz: 0 });
      const first: number[] = [];
      let frames = 0;
      for (let i = 0; i < 600; i++) {
        stepBall(ball, DT, () => 0.5);
        if (i > 0 && i < 3) first.push(ball.vx);
        frames = i + 1;
        if (ball.vx < 0.5) break;
      }
      setBallModel('legacy');
      return { ratio: first[1] / first[0], frames };
    };
    const legacy = decay('legacy');
    const shared = decay('shared');
    console.log(`ground decay  legacy ${legacy.ratio.toFixed(3)}/frame, ${legacy.frames} frames  |  ` +
      `shared ${shared.ratio.toFixed(3)}/frame, ${shared.frames} frames`);
    expect(legacy.ratio).toBeLessThan(0.85);
    expect(shared.ratio).toBeGreaterThan(0.95);
    expect(shared.frames).toBeGreaterThan(legacy.frames * 5);
  });

  it('still reports boundary, goal line and post collisions whichever model runs', () => {
    for (const model of ['legacy', 'shared'] as const) {
      setBallModel(model);
      const rng = stream(3);
      // A ball running at the boundary line: nothing to bounce, so this tests
      // the post-processing around the model rather than the model.
      const ball = makeBall({ x: 90, y: 0.15, z: 0, vx: 30, vy: 0, vz: 0 });
      let crossed = false;
      for (let i = 0; i < 600 && !crossed; i++) {
        crossed = stepBall(ball, DT, rng).crossedBoundary;
      }
      expect(crossed, model).toBe(true);
    }
    setBallModel('legacy');
  });

  it('does not let spin push the ball along its own path', () => {
    // The shipped model adds spin*1.4 to vz whatever direction the ball is
    // travelling, so a kick down the ground has its curve added along the kick.
    // The shared model curves perpendicular to travel.
    setBallModel('legacy');
    const alongZLegacy = makeBall({ x: 0, y: 2, z: 0, vx: 0, vy: 3, vz: 18, spin: 1 });
    for (let i = 0; i < 30; i++) stepBall(alongZLegacy, DT, () => 0.5);
    setBallModel('shared');
    const alongZShared = makeBall({ x: 0, y: 2, z: 0, vx: 0, vy: 3, vz: 18, spin: 1 });
    for (let i = 0; i < 30; i++) stepBall(alongZShared, DT, () => 0.5);
    setBallModel('legacy');
    // Legacy accelerates the ball straight down the ground; shared bends it.
    expect(Math.abs(alongZLegacy.z - alongZShared.z)).toBeGreaterThan(0.1);
    expect(Math.abs(alongZShared.x)).toBeGreaterThan(0.1);
    expect(Math.abs(alongZLegacy.x)).toBeLessThan(1e-9);
  });
});
