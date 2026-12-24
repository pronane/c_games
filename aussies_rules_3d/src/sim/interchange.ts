/**
 * Tiredness and the interchange bench. Running costs a player, easing off gives some of it back, and
 * resting on the bench gives back more. Tired men are changed when play is dead anyway: after a goal
 * and between quarters, so nobody appears or vanishes in front of the camera.
 */
import { slotOf, type MatchState, type PlayerState, type TeamId } from '../rules/types';

/** What a metre at a run costs, and a metre flat out. */
const RUN_COST = 0.00085;
const SPRINT_COST = 0.0016;
const SPRINT_SPEED = 7;
/** Given back each second while he walks or stands, and while he sits out. */
const EASY_SPEED = 3;
const EASY_REST = 0.006;
const BENCH_REST = 0.011;
/** Given back to everyone by a break between quarters. */
export const BREAK_REST = 0.35;
/** Nobody is ever quite out on his feet. */
export const LEAST = 0.35;

/** Come off below this, for someone at least this much fresher. */
const TIRED = 0.72;
const FRESHER = 0.15;
const CHANGES_AFTER_GOAL = 2;
const CHANGES_AT_BREAK = 4;

const clamp = (v: number) => Math.max(LEAST, Math.min(1, v));

/** One tick of running or resting on the field. */
export function tire(p: PlayerState, speed: number, dt: number): number {
  if (speed < EASY_SPEED) return clamp(p.stamina + EASY_REST * dt);
  // An iron man pays two thirds of what a sprinter without lungs does.
  const lungs = 1.25 - 0.5 * p.stats.endurance;
  return clamp(p.stamina - speed * dt * (speed > SPRINT_SPEED ? SPRINT_COST : RUN_COST) * lungs);
}

export function restOnBench(p: PlayerState, dt: number): number {
  return clamp(p.stamina + BENCH_REST * dt);
}

/** Who comes off for whom, most tired first. The man on the controls stays on. */
export function planChanges(s: MatchState, team: TeamId, atBreak: boolean, keep: number): { off: number; on: number }[] {
  const left = s.settings.rotationCap - s.rotations[team];
  const most = Math.min(left, atBreak ? CHANGES_AT_BREAK : CHANGES_AFTER_GOAL);
  const mine = s.players.filter((p) => p.team === team);
  const tired = mine.filter((p) => !p.onBench && p.id !== keep && p.stamina < TIRED)
    .sort((a, b) => a.stamina - b.stamina || slotOf(a) - slotOf(b));
  const fresh = mine.filter((p) => p.onBench).sort((a, b) => b.stamina - a.stamina || slotOf(a) - slotOf(b));
  const out: { off: number; on: number }[] = [];
  for (const off of tired) {
    const on = fresh[out.length];
    if (out.length >= most || !on || on.stamina < off.stamina + FRESHER) break;
    out.push({ off: off.id, on: on.id });
  }
  return out;
}
