/** Field geometry for the MCG-scale oval. Pure functions, metres. */
import { FIELD, type Ends } from './types';

/**
 * Distance from the centre to the boundary in the direction `angle` (a true
 * polar angle, as `atan2(z, x)` gives). Not the superellipse parameter: the two
 * only agree on the axes, see `boundaryCurvePoint`.
 */
export function boundaryRadiusAt(angle: number): number {
  const { boundaryA: a, boundaryB: b, shapeN: n } = FIELD;
  return Math.pow(
    Math.pow(Math.abs(Math.cos(angle)) / a, n) + Math.pow(Math.abs(Math.sin(angle)) / b, n),
    -1 / n
  );
}

/**
 * Point on the boundary line at superellipse parameter `t` (0..2π) - what the
 * pitch line and the minimaps draw. `t` is not the polar angle of the point.
 */
export function boundaryCurvePoint(t: number): { x: number; z: number } {
  const { boundaryA: a, boundaryB: b, shapeN: n } = FIELD;
  const c = Math.cos(t);
  const s = Math.sin(t);
  return {
    x: Math.sign(c) * Math.pow(Math.abs(c), 2 / n) * a,
    z: Math.sign(s) * Math.pow(Math.abs(s), 2 / n) * b,
  };
}

/** True when the whole ball is outside the boundary (given as ball radius). */
export function isOutOfBounds(x: number, z: number, ballRadius = 0.15): boolean {
  const { boundaryA: a, boundaryB: b, shapeN: n } = FIELD;
  const v = Math.pow(Math.abs(x) / (a + ballRadius), n) + Math.pow(Math.abs(z) / (b + ballRadius), n);
  return v > 1;
}

/** Distance to the boundary along the outward normal-ish (positive inside). */
export function metresInside(x: number, z: number): number {
  const { boundaryA: a, boundaryB: b, shapeN: n } = FIELD;
  const v = Math.pow(Math.abs(x) / a, n) + Math.pow(Math.abs(z) / b, n);
  // approximate: scale factor to reach the boundary from the origin
  const t = Math.pow(v, 1 / n);
  return (1 - t) * Math.min(a, b);
}

/** The way a team is kicking, along x: it depends on the quarter (Law 12.1). */
export function attackDir(team: 0 | 1, ends: Ends): Ends {
  return team === 0 ? ends : (-ends as Ends);
}

/** Which goal a team attacks this quarter. */
export function attackGoalX(team: 0 | 1, ends: Ends): number {
  return attackDir(team, ends) * FIELD.goalLineX;
}

export function defendGoalX(team: 0 | 1, ends: Ends): number {
  return -attackGoalX(team, ends);
}

/** Who is attacking the goal at this end. */
export function attackerAt(x: number, ends: Ends): 0 | 1 {
  return x * ends > 0 ? 0 : 1;
}

/**
 * Keep a target spot in front of both goal lines, so the deepest players of a
 * team's shape stand off the line and not on it.
 */
export function inFrontOfGoals(x: number, margin = 4): number {
  const limit = FIELD.goalLineX - margin;
  return Math.max(-limit, Math.min(limit, x));
}

/** Inside the 50 m arc of the goal a team attacks (or defends). */
export function insideAttackArc(x: number, z: number, team: 0 | 1, ends: Ends): boolean {
  const gx = attackGoalX(team, ends);
  return Math.hypot(x - gx, z) <= FIELD.arcRadius;
}

export function insideDefendArc(x: number, z: number, team: 0 | 1, ends: Ends): boolean {
  return insideAttackArc(x, z, team === 0 ? 1 : 0, ends);
}

/**
 * Between the two 50 m arcs, where the 2026 last-disposal law applies. The arcs
 * are circles, so they meet the boundary line far closer to goal than they cross
 * the middle of the ground.
 */
export function betweenArcs(x: number, z = 0): boolean {
  return Math.hypot(FIELD.goalLineX - Math.abs(x), z) > FIELD.arcRadius;
}

/** Goal line crossing detector. Returns 'goal' | 'behind' | 'post' | null. */
export type ScoreCrossing =
  | { kind: 'goal'; team: 0 | 1 }
  | { kind: 'behind'; team: 0 | 1 }
  | { kind: 'goalPost' }
  | { kind: 'behindPost' }
  | null;

/**
 * Decide what a ball crossing the goal line at (x≈±goalLineX, z) scored.
 * `team` is the team attacking that end.
 */
export function scoreAtCrossing(crossX: number, z: number, ends: Ends): ScoreCrossing {
  const side = attackerAt(crossX, ends);
  const az = Math.abs(z);
  if (az <= FIELD.goalPostHalf) return { kind: 'goal', team: side };
  if (az <= FIELD.behindPostHalf) return { kind: 'behind', team: side };
  return null;
}

/** Nearest post kind at a crossing point (for post-hit rules). */
export function postHitAt(_x: number, z: number): 'goalPost' | 'behindPost' | null {
  const az = Math.abs(z);
  // post collision checked in physics; helper classifies by |z|
  if (Math.abs(az - FIELD.goalPostHalf) < 0.35) return 'goalPost';
  if (Math.abs(az - FIELD.behindPostHalf) < 0.35) return 'behindPost';
  return null;
}

/** Goal square test: within 9 m of the goal line, between the goal posts. */
export function inGoalSquare(x: number, z: number, defendingTeam: 0 | 1, ends: Ends): boolean {
  const gx = defendGoalX(defendingTeam, ends);
  const depth = Math.abs(x - gx);
  return depth <= FIELD.goalSquareDepth && Math.abs(z) <= FIELD.goalPostHalf;
}

export function inCentreSquare(x: number, z: number): boolean {
  return Math.abs(x) <= FIELD.centreSquareHalf && Math.abs(z) <= FIELD.centreSquareHalf;
}

export function inCentreCircle(x: number, z: number): boolean {
  return Math.hypot(x, z) <= FIELD.centreCircleRadius;
}

/** The z of the boundary line at `x`, on the positive side. */
export function lineAt(x: number): number {
  const k = Math.min(0.999, Math.abs(x) / FIELD.boundaryA);
  return FIELD.boundaryB * Math.pow(1 - Math.pow(k, FIELD.shapeN), 1 / FIELD.shapeN);
}

/** Point where the ball crossed the boundary, extrapolating from two samples. */
export function boundaryCrossing(
  x0: number, z0: number, x1: number, z1: number
): { x: number; z: number } {
  // binary search the segment for the boundary
  let lo = 0;
  let hi = 1;
  for (let i = 0; i < 24; i++) {
    const m = (lo + hi) / 2;
    const x = x0 + (x1 - x0) * m;
    const z = z0 + (z1 - z0) * m;
    if (isOutOfBounds(x, z, 0)) hi = m;
    else lo = m;
  }
  return { x: x0 + (x1 - x0) * hi, z: z0 + (z1 - z0) * hi };
}

/** Clamp a kick-in / free-kick spot so it is inside the boundary. */
export function clampInside(x: number, z: number, margin = 1.0): { x: number; z: number } {
  if (!isOutOfBounds(x, z, -margin)) return { x, z };
  const ang = Math.atan2(z, x);
  const r = boundaryRadiusAt(ang) - margin;
  return { x: Math.cos(ang) * r, z: Math.sin(ang) * r };
}
