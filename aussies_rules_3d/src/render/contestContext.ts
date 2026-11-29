import type { MatchState } from '../rules/types';
import { predictDrop } from '../sim/ball';
import { clampInside } from '../rules/field';
/** Bounded immediate context; distant selection/roster never drives zoom. */
export function contestContext(state: MatchState) {
  const b = state.ball;
  const drop = b.mode === 'loose' && b.y > 2 ? predictDrop(b) : b;
  const anchor = clampInside(drop.x, drop.z, 2);
  const players = state.players.filter(p => !p.onBench && Math.hypot(p.x - anchor.x, p.z - anchor.z) <= 18)
    .sort((a, c) => Math.hypot(a.x - anchor.x, a.z - anchor.z) - Math.hypot(c.x - anchor.x, c.z - anchor.z) || a.id - c.id)
    .slice(0, 4);
  return { anchor, players };
}
