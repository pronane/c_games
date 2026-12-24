/**
 * Shots at goal (#1053): how wide the goal looks from a spot, how much a kick
 * sprays, and the chance of a goal that follows from the two.
 *
 * One spread drives both the AI's decision to shoot and the kick it then takes,
 * so distance and angle need no rules of their own: a longer or tighter shot is
 * simply a smaller target for the same kick.
 */
import { attackGoalX } from '../rules/field';
import { FIELD, type Ends, PlayerState, TeamId } from '../rules/types';
import type { Difficulty } from './teamPlan';

/** Longest shot worth taking: launchKick's 60 m, less the drop to the line. */
export const MAX_SHOT_METRES = 52;

/** Half the gap a ball gets through: a shot that brushes a post is a behind. */
const CLEAR_HALF = FIELD.goalPostHalf - FIELD.postCollisionHalfWidth;

/** Direction to the middle of the goal and half the angle between the posts. */
export function goalWindow(x: number, z: number, team: TeamId, ends: Ends): { dirX: number; dirZ: number; half: number; dist: number } {
  const dx = attackGoalX(team, ends) - x;
  const a = Math.atan2(-CLEAR_HALF - z, dx);
  const b = Math.atan2(CLEAR_HALF - z, dx);
  let span = b - a;
  if (span > Math.PI) span -= 2 * Math.PI;
  if (span < -Math.PI) span += 2 * Math.PI;
  const mid = a + span / 2;
  return { dirX: Math.cos(mid), dirZ: Math.sin(mid), half: Math.abs(span) / 2, dist: Math.hypot(dx, z) };
}

/**
 * Standard deviation of an AI kick's direction, radians (and of its length, as
 * a fraction, on a pass). 0.094 for an average kicker's set shot is about 68%
 * from 30 m in front and 45% from 50 m.
 */
export function kickSpread(p: PlayerState, difficulty: Difficulty, opts: { setShot: boolean; pressured: boolean }): number {
  const skill = 1.35 - 0.5 * p.stats.kicking;
  const level = difficulty === 'afl' ? 1 : difficulty === 'club' ? 1.15 : 1.35;
  // The faster he is moving, the harder it is to kick straight.
  const pace = Math.hypot(p.vx, p.vz);
  const run = opts.setShot ? 1 : 1.62 + 0.4 * Math.min(1, Math.max(0, (pace - 3) / 5));
  const pressure = !opts.setShot && opts.pressured ? 1.5 : 1;
  return 0.094 * skill * level * run * pressure;
}

/** Chance a shot with this spread passes between the goal posts. */
export function goalChance(half: number, spread: number): number {
  // erf, Abramowitz & Stegun 7.1.26
  const x = half / (spread * Math.SQRT2);
  const t = 1 / (1 + 0.3275911 * x);
  const poly = ((((1.061405429 * t - 1.453152027) * t + 1.421413741) * t - 0.284496736) * t + 0.254829592) * t;
  return 1 - poly * Math.exp(-x * x);
}

/** Two uniform samples to one standard normal, capped at three deviations. */
export function normalSample(rng: () => number): number {
  const u = Math.max(1e-9, rng());
  const n = Math.sqrt(-2 * Math.log(u)) * Math.cos(2 * Math.PI * rng());
  return Math.max(-3, Math.min(3, n));
}
