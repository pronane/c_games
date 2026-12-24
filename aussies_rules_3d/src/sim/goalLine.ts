/**
 * Aussie Rules goal-line / behind-line defender behaviour (#321).
 *
 * Pure AFL ruleset: NO soccer-style goalkeeper mechanics (no goal-line dive catches
 * or keeper kick-outs). Models goal-line spoil/touch, pressure-driven rushed behind
 * vs deliberate-rush avoidance, and 9 m goal-square kick-in positioning.
 */
import { FIELD, type BallState, type Ends, type PlayerState, type TeamId } from '../rules/types';
import { attackDir, defendGoalX, scoreAtCrossing, type ScoreCrossing } from '../rules/field';

export type AussieGoalLineAction =
  | 'guardSquare'
  | 'spoilTouch'
  | 'rushBehind'
  | 'kickIn';

export interface AussieGoalLineDecision {
  action: AussieGoalLineAction;
  targetX: number;
  targetZ: number;
  willIntercept: boolean;
  crossing: ScoreCrossing;
  timeToLine: number;
}

const GRAVITY = 9.81;

export function predictGoalLineCrossing(
  ball: BallState,
  defendingTeam: TeamId,
  ends: Ends,
  maxLookahead = 2.5
): { valid: boolean; timeToLine: number; crossingZ: number; crossingY: number; crossing: ScoreCrossing } {
  const goalX = defendGoalX(defendingTeam, ends);
  const inwardDir = attackDir(defendingTeam, ends);
  const towardGoalVx = -ball.vx * inwardDir;
  const distToLine = (ball.x - goalX) * inwardDir;
  if (ball.mode !== 'loose' || towardGoalVx <= 0.25 || distToLine < 0) {
    return { valid: false, timeToLine: 0, crossingZ: ball.z, crossingY: ball.y, crossing: null };
  }
  const timeToLine = distToLine / towardGoalVx;
  if (timeToLine > maxLookahead) {
    return { valid: false, timeToLine: 0, crossingZ: ball.z, crossingY: ball.y, crossing: null };
  }
  const crossingZ = ball.z + ball.vz * timeToLine;
  const crossingY = Math.max(0.15, ball.y + ball.vy * timeToLine - 0.5 * GRAVITY * timeToLine * timeToLine);
  const crossing = scoreAtCrossing(goalX, crossingZ, ends);
  return { valid: true, timeToLine, crossingZ, crossingY, crossing };
}

export function decideGoalLineDefence(
  defender: PlayerState,
  ball: BallState,
  ends: Ends,
  opts: { restartKickIn?: boolean; underPressure?: boolean } = {}
): AussieGoalLineDecision {
  const goalX = defendGoalX(defender.team, ends);
  const inwardDir = attackDir(defender.team, ends);

  if (opts.restartKickIn) {
    return {
      action: 'kickIn',
      targetX: goalX + inwardDir * Math.min(FIELD.goalSquareDepth - 1.0, 8.0),
      targetZ: 0,
      willIntercept: false,
      crossing: null,
      timeToLine: 0,
    };
  }

  const pred = predictGoalLineCrossing(ball, defender.team, ends);
  if (pred.valid && pred.crossing?.kind === 'goal') {
    const reqZ = Math.max(-FIELD.goalPostHalf, Math.min(FIELD.goalPostHalf, pred.crossingZ));
    const spotX = goalX + inwardDir * 0.6;
    const dist = Math.hypot(spotX - defender.x, reqZ - defender.z);
    const effSpeed = 6.2 + defender.stats.speed * 2.2;
    const reactionDelay = 0.18 - defender.stats.marking * 0.10;
    const availTime = Math.max(0, pred.timeToLine - reactionDelay);
    const maxCover = effSpeed * availTime + 0.85;
    if (dist <= maxCover && pred.crossingY <= FIELD.spoilReachHeight) {
      const inSquare = Math.abs(ball.x - goalX) <= FIELD.goalSquareDepth;
      return {
        action: opts.underPressure && inSquare ? 'rushBehind' : 'spoilTouch',
        targetX: spotX,
        targetZ: reqZ,
        willIntercept: true,
        crossing: pred.crossing,
        timeToLine: pred.timeToLine,
      };
    }
  }

  return {
    action: 'guardSquare',
    targetX: goalX + inwardDir * 2.2,
    targetZ: Math.max(-FIELD.goalPostHalf, Math.min(FIELD.goalPostHalf, ball.z * 0.35)),
    willIntercept: false,
    crossing: pred.crossing,
    timeToLine: pred.timeToLine,
  };
}
