/**
 * A set shot at goal: he walks back from his mark, turns, runs in on a straight line to the middle of
 * the goal and kicks it before he reaches the mark, while an opponent stands on it.
 */
import type { Ends, FreeKick, PlayerState, TeamId } from '../rules/types';
import { attackGoalX, clampInside } from '../rules/field';

/** How far back from the mark he starts his run. */
export const RUN_UP_METRES = 8;
/** He starts his swing this far short of the mark. The ball leaves him about 2 m further on, clear of the man standing it. */
const KICK_SHORT_METRES = 5.5;
/** Give up on the routine and kick: the umpire's eight seconds are nearly gone. */
const HURRY_S = 5.6;
const WALK = 0.85;
const RUN = 0.8;

interface Line { x: number; z: number; dirX: number; dirZ: number }

/** The mark, and the direction from it to the middle of the goal. */
function shotLine(fk: FreeKick, ends: Ends): Line {
  const dx = attackGoalX(fk.team, ends) - fk.markX;
  const d = Math.hypot(dx, fk.markZ) || 1;
  return { x: fk.markX, z: fk.markZ, dirX: dx / d, dirZ: -fk.markZ / d };
}

export interface RunUpStep { moveX: number; moveZ: number; sprint: boolean; kick: boolean }

/** One tick of the routine. `going` is whether he has turned and started in; the caller keeps it. */
export function runUp(p: PlayerState, fk: FreeKick, heldTime: number, going: boolean, ends: Ends): RunUpStep & { going: boolean } {
  const l = shotLine(fk, ends);
  const back = (l.x - p.x) * l.dirX + (l.z - p.z) * l.dirZ; // metres behind the mark
  const start = clampInside(l.x - l.dirX * RUN_UP_METRES, l.z - l.dirZ * RUN_UP_METRES, 1.5);
  const togo = Math.hypot(start.x - p.x, start.z - p.z);
  if (!going && togo > 0.6 && heldTime < HURRY_S - 2) {
    return { moveX: ((start.x - p.x) / togo) * WALK, moveZ: ((start.z - p.z) / togo) * WALK, sprint: false, kick: false, going: false };
  }
  // In: aim at the mark, so he stays on the line whatever the walk back did to him.
  const inX = l.x + l.dirX * 4 - p.x;
  const inZ = l.z + l.dirZ * 4 - p.z;
  const d = Math.hypot(inX, inZ) || 1;
  const facing = Math.cos(p.facing) * l.dirX + Math.sin(p.facing) * l.dirZ > 0.9;
  return {
    moveX: (inX / d) * RUN, moveZ: (inZ / d) * RUN, sprint: false, going: true,
    kick: (facing && back <= KICK_SHORT_METRES) || heldTime > HURRY_S,
  };
}

/** Where the man on the mark stands: on it, square to the kicker. */
export function manOnTheMark(fk: FreeKick, ends: Ends): { x: number; z: number } {
  const l = shotLine(fk, ends);
  return clampInside(l.x + l.dirX * 1.2, l.z + l.dirZ * 1.2, 0.5);
}

/** The nearest opponent who can get there stands the mark. */
export function pickManOnTheMark(players: readonly PlayerState[], fk: FreeKick, ends: Ends): number {
  const at = manOnTheMark(fk, ends);
  let best = -1;
  let far = 25;
  for (const p of players) {
    if (p.team === (fk.team as TeamId) || p.onBench || p.down) continue;
    const d = Math.hypot(p.x - at.x, p.z - at.z);
    if (d < far) { far = d; best = p.id; }
  }
  return best;
}
