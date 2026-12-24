import { describe, it, expect } from 'vitest';
import { FIELD, type BallState, type PlayerState } from '../src/rules/types';
import { decideGoalLineDefence, predictGoalLineCrossing } from '../src/sim/goalLine';
import { stepBall } from '../src/sim/ball';

function makeDefender(team: 0 | 1): PlayerState {
  return {
    id: 1,
    team,
    number: 3,
    name: 'Full Back',
    role: 'fullback',
    stats: { speed: 0.85, strength: 0.85, kicking: 0.75, marking: 0.85, tackling: 0.85, endurance: 0.8 },
    distanceRun: 0,
    stamina: 1,
    sprintRamp: 0,
    tackleCooldown: 0,
    x: team === 0 ? -FIELD.goalLineX + 1.0 : FIELD.goalLineX - 1.0,
    z: 0.5,
    y: 0,
    vx: 0,
    vy: 0,
    vz: 0,
    facing: 0,
    onBench: false,
  };
}

function makeBall(overrides: Partial<BallState> = {}): BallState {
  return {
    x: FIELD.goalLineX - 18,
    y: 1.8,
    z: 1.2,
    vx: 20,
    vy: 4,
    vz: 0,
    spin: 0,
    tumble: 0,
    mode: 'loose',
    holderId: null,
    kickedById: null,
    kickedFromX: 0,
    kickedFromZ: 0,
    kickDistance: 0,
    kickedAt: 0,
    touched: false,
    bounced: false,
    lastDisposal: 'kick',
    handballedById: null,
    ...overrides,
  };
}

describe('AFL goal-line and scoring-post behaviour (#321)', () => {
  it('detects behind vs goal trajectories from validated FIELD dimensions', () => {
    const ball = makeBall({ x: FIELD.goalLineX - 20, z: FIELD.goalPostHalf + 2.0, vx: 22, vy: 5 });
    const pred = predictGoalLineCrossing(ball, 1, 1);
    expect(pred.valid).toBe(true);
    expect(pred.crossing?.kind).toBe('behind');
  });

  it('uses goal-line spoil touch rather than soccer-style keeper catches', () => {
    const def = makeDefender(1);
    const ball = makeBall();
    const d = decideGoalLineDefence(def, ball, 1, { underPressure: false });
    expect(d.willIntercept).toBe(true);
    expect(d.action).toBe('spoilTouch');
  });

  it('rushes behind only when under pressure inside the 9m goal square', () => {
    const def = makeDefender(1);
    const ball = makeBall({ x: FIELD.goalLineX - 6 });
    const d = decideGoalLineDefence(def, ball, 1, { underPressure: true });
    expect(d.action).toBe('rushBehind');
  });

  it('reads post collision dimensions from FIELD data', () => {
    const ball = makeBall({
      x: FIELD.goalLineX - 0.1,
      y: 3.0,
      z: FIELD.behindPostHalf,
      vx: 20,
      vy: 0,
    });
    const res = stepBall(ball, 0.02, () => 0.5);
    expect(res.postHit).toBe('behindPost');
    expect(ball.vx).toBeLessThan(0);
  });
});
