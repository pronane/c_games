import { describe, expect, it } from 'vitest';
import { readFileSync } from 'node:fs';
import { RulesEngine } from '../src/rules/engine';
import { betweenArcs, boundaryCurvePoint, inGoalSquare } from '../src/rules/field';
import {
  applyFiftyMetrePenalty,
  checkSixSixSix,
  decideKickIn,
  decideMark,
  decideOutOfBounds,
  decideRunTooFar,
  makeFreeKick,
  mustStand,
  ruckCrossedCentre,
  scoreLineOutcome,
} from '../src/rules/laws';
import { AFL_SETTINGS, BallState, FIELD, MatchSettings, PlayerState } from '../src/rules/types';

function makeBall(over: Partial<BallState> = {}): BallState {
  return {
    x: 0,
    y: 1,
    z: 0,
    vx: 0,
    vy: 0,
    vz: 0,
    spin: 0,
    tumble: 0,
    mode: 'held',
    holderId: 1,
    kickedById: 2,
    kickedFromX: 0,
    kickedFromZ: 0,
    kickDistance: 20,
    kickedAt: 0,
    touched: false,
    bounced: false,
    lastDisposal: 'kick',
    handballedById: null,
    ...over,
  };
}

function makePlayer(id: number, team: 0 | 1, x = 0, z = 0, onBench = false): PlayerState {
  return {
    id,
    team,
    number: id,
    name: `P${id}`,
    role: 'midfielder',
    stats: { speed: 0.8, strength: 0.8, kicking: 0.8, marking: 0.8, tackling: 0.8, endurance: 0.8 },
    distanceRun: 0,
    stamina: 1,
    sprintRamp: 0,
    tackleCooldown: 0,
    x,
    z,
    y: 0,
    vx: 0,
    vy: 0,
    vz: 0,
    facing: 0,
    onBench,
  };
}

const FAST: MatchSettings = { ...AFL_SETTINGS, quarterSeconds: 120, seed: 99 };

describe('AFL 2026 rules boundary conditions (#699)', () => {
  it('enforces exact 15.0 m mark threshold (14.99 m play-on vs 15.00 m mark)', () => {
    const catcher = makePlayer(1, 0);
    expect(decideMark(makeBall({ kickDistance: 14.99 }), catcher)).toEqual({
      kind: 'playOn',
      reason: 'short',
    });
    expect(decideMark(makeBall({ kickDistance: 15.0 }), catcher)).toEqual({
      kind: 'mark',
      team: 0,
      playerId: 1,
    });
  });

  it('enforces exact 15.0 m running bounce threshold and bounce reset', () => {
    expect(decideRunTooFar(15.0, false).kind).toBe('ok');
    expect(decideRunTooFar(15.01, false).kind).toBe('freeKick');
    expect(decideRunTooFar(40.0, true).kind).toBe('ok');
  });

  it('enforces 5.0 m protected area (stand rule) boundary', () => {
    const fk = makeFreeKick(0, 1, 20, 0, 'mark');
    expect(mustStand(makePlayer(9, 1, 25.0, 0), fk)).toBe(true);
    expect(mustStand(makePlayer(9, 1, 25.01, 0), fk)).toBe(false);
    expect(mustStand(makePlayer(2, 0, 21.0, 0), fk)).toBe(false);
  });

  it('advances 50 m penalty outside 50 and brings inside-50 marks to top of goal square', () => {
    const outside = makeFreeKick(0, 1, 0, 0, 'mark');
    const upOut = applyFiftyMetrePenalty(outside, 1);
    expect(upOut.x).toBeCloseTo(50, 5);
    expect(upOut.fiftyMetres).toBe(true);

    const inside = makeFreeKick(0, 1, FIELD.goalLineX - 25, 0, 'mark');
    const upIn = applyFiftyMetrePenalty(inside, 1);
    expect(upIn.x).toBeCloseTo(FIELD.goalLineX - FIELD.goalSquareDepth, 5);
    expect(upIn.isSetShot).toBe(true);
  });

  it('enforces 8.0 s kick-in clock and goal-square boundaries', () => {
    const gx = FIELD.goalLineX;
    expect(inGoalSquare(gx - FIELD.goalSquareDepth, FIELD.goalPostHalf, 1, 1)).toBe(true);
    expect(inGoalSquare(gx - FIELD.goalSquareDepth - 0.01, 0, 1, 1)).toBe(false);
    expect(inGoalSquare(gx - 2, FIELD.goalPostHalf + 0.01, 1, 1)).toBe(false);

    expect(decideKickIn(makeBall(), 1, gx - 4, 0, null, null, false, false, 8.0, 1)).toEqual({
      kind: 'ok',
    });
    expect(decideKickIn(makeBall(), 1, gx - 4, 0, null, null, false, false, 8.01, 1)).toEqual({
      kind: 'freeKick',
      reason: 'kickInNotCleared',
      toTeam: 0,
      x: gx - 4,
      z: 0,
    });
  });

  it('handles RulesEngine 8 s shot-clock expiry differently for kickIn vs mark/freeKick', () => {
    const e1 = new RulesEngine(FAST);
    e1.buildTeams();
    e1.startMatch();
    e1.step(2);
    e1.startKickIn(1);
    e1.step(FIELD.restartSeconds + 0.05);
    expect(e1.state.phase).toBe('freeKick');
    expect(e1.state.freeKick?.reason).toBe('kickInNotCleared');
    expect(e1.state.freeKick?.team).toBe(0);

    const e2 = new RulesEngine(FAST);
    e2.buildTeams();
    e2.startMatch();
    e2.step(2);
    const taker = e2.state.players.find((p) => p.team === 0 && !p.onBench)!;
    e2.awardFreeKick(makeFreeKick(0, taker.id, 10, 5, 'mark', { isMark: true }));
    e2.step(FIELD.restartSeconds + 0.05);
    expect(e2.state.phase).toBe('ballUp');
  });

  it('enforces the 2026 last-disposal law up to the 50 m arcs, and the smother exemption', () => {
    const corridorEdge = FIELD.goalLineX - FIELD.arcRadius; // 19.0 m, through the middle
    expect(betweenArcs(corridorEdge - 0.01)).toBe(true);
    expect(betweenArcs(corridorEdge + 0.01)).toBe(false);
    // The arc is a circle: it meets the boundary line where that is 50 m from goal.
    let line = 0;
    for (let t = 0; t < Math.PI / 2; t += 1e-4) {
      const p = boundaryCurvePoint(t);
      if (Math.hypot(FIELD.goalLineX - p.x, p.z) > FIELD.arcRadius) { line = t; break; }
    }
    const inPocket = boundaryCurvePoint(line - 0.002);
    const between = boundaryCurvePoint(line + 0.002);
    expect(between.x).toBeGreaterThan(50);
    expect(betweenArcs(inPocket.x, inPocket.z)).toBe(false);
    expect(betweenArcs(between.x, between.z)).toBe(true);

    const bounced = makeBall({ mode: 'loose', holderId: null, bounced: true, lastDisposal: 'handball' });
    expect(decideOutOfBounds(bounced, between.x, between.z, 0, false, false).kind).toBe(
      'lastDisposal'
    );
    expect(decideOutOfBounds(bounced, inPocket.x, inPocket.z, 0, false, false).kind).toBe(
      'throwIn'
    );
    expect(decideOutOfBounds(bounced, between.x, between.z, 0, true, false).kind).toBe(
      'throwIn'
    );
  });

  it('enforces goal-line post tolerances and where a deliberate rushed behind is kicked from', () => {
    const gx = FIELD.goalLineX;
    // scoreLineOutcome uses a 0.3 m post-strike tolerance around goalPostHalf (3.2 m)
    expect(scoreLineOutcome(makeBall({ mode: 'loose', holderId: null }), gx, 2.89, 0, false, 1)).toEqual({
      kind: 'goal',
      team: 0,
      points: 6,
    });
    expect(scoreLineOutcome(makeBall({ mode: 'loose', holderId: null }), gx, 2.91, 0, false, 1)).toEqual({
      kind: 'goalPost',
      behindTeam: 0,
    });
    expect(scoreLineOutcome(makeBall({ mode: 'loose', holderId: null }), gx, 3.2, 0, false, 1)).toEqual({
      kind: 'goalPost',
      behindTeam: 0,
    });
    expect(scoreLineOutcome(makeBall({ mode: 'loose', holderId: null }), gx, 3.51, 0, false, 1)).toEqual({
      kind: 'behind',
      team: 0,
      points: 1,
    });
    expect(scoreLineOutcome(makeBall({ mode: 'loose', holderId: null }), gx, 9.6, 0, false, 1)).toEqual({
      kind: 'behindPostOnFull',
      freeKickTeam: 1,
    });
    expect(
      scoreLineOutcome(makeBall({ mode: 'loose', holderId: null, bounced: true }), gx, 9.6, 0, false, 1)
    ).toEqual({
      kind: 'behindPostBounced',
    });

    const e = new RulesEngine(FAST);
    e.buildTeams();
    e.startMatch();
    e.step(2);
    e.onGoalLineCrossed(gx, 2.0, { deliberateRush: true });
    expect(e.state.scores[0].behinds).toBe(1);
    expect(e.state.phase).toBe('freeKick');
    expect(e.state.freeKick?.reason).toBe('deliberateRushedBehind');
    expect(e.state.freeKick?.team).toBe(0);
    // Law 18.11.3: the middle of the goal line, or where it crossed the behind line.
    expect(e.state.freeKick?.x).toBeCloseTo(gx - 1, 5);
    expect(e.state.freeKick?.z).toBeCloseTo(0, 5);
    e.onGoalLineCrossed(gx, 6.5, { deliberateRush: true });
    expect(e.state.freeKick?.z).toBeCloseTo(6.5, 5);
  });

  it('enforces centre-circle ruck line (10.0 m) and 6-6-6 placement check', () => {
    expect(ruckCrossedCentre(10.0, 0, 'opposition')).toBe(false);
    expect(ruckCrossedCentre(10.01, 0, 'opposition')).toBe(true);
    expect(ruckCrossedCentre(15.0, 0, 'own')).toBe(false);

    const e = new RulesEngine(FAST);
    e.buildTeams();
    e.startMatch();
    expect(checkSixSixSix(e.state.players, 0, 1).ok).toBe(true);
    expect(checkSixSixSix(e.state.players, 1, 1).ok).toBe(true);
  });

  it('enforces the 2026 75-rotation interchange cap while keeping 18 on field', () => {
    const e = new RulesEngine(FAST);
    e.buildTeams();
    e.startMatch();
    for (let r = 0; r < AFL_SETTINGS.rotationCap; r++) {
      const off = e.state.players.find((p) => p.team === 0 && !p.onBench)!;
      const on = e.state.players.find((p) => p.team === 0 && p.onBench)!;
      expect(e.interchange(0, off.id, on.id)).toBe(true);
    }
    expect(e.state.rotations[0]).toBe(75);
    expect(e.state.players.filter((p) => p.team === 0 && !p.onBench)).toHaveLength(18);
    const off76 = e.state.players.find((p) => p.team === 0 && !p.onBench)!;
    const on76 = e.state.players.find((p) => p.team === 0 && p.onBench)!;
    expect(e.interchange(0, off76.id, on76.id)).toBe(false);
    expect(e.state.rotations[0]).toBe(75);
  });

  it('keeps Aussie Rules 3D laws and RULES.md free of Gaelic-specific terminology', () => {
    const files = [
      '../src/rules/types.ts',
      '../src/rules/field.ts',
      '../src/rules/laws.ts',
      '../src/rules/engine.ts',
      '../RULES.md',
    ];
    const gaelicPattern = /\b(solo|h-post|sin bin|square ball|fisted point|two-pointer|45m)\b/i;
    for (const rel of files) {
      const text = readFileSync(new URL(rel, import.meta.url), 'utf8');
      expect(text, `${rel} should not contain Gaelic terminology`).not.toMatch(gaelicPattern);
    }
  });
});
