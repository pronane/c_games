/**
 * After a goal: the kicker runs off towards the nearest of his own, they run to him, the beaten
 * defenders stand and look, and everyone else walks back to the middle. The clock is stopped, so none of
 * it touches play; the players are put in their places for the ball-up afterwards.
 */
import { slotOf, type Celebration, type MatchState, type PlayerState } from '../rules/types';
import { clampInside } from '../rules/field';

/** He runs off this long, then stops for them to catch him. */
const RUN_OFF_S = 1.0;
const MATES = 5;
/** Further away than this they do not get there in time. */
const MATE_METRES = 45;
const BEATEN = 3;
/** How close they get round him, metres. */
const HUDDLE_RADIUS = 1.05;
/** Bodies in the huddle may be this close; everywhere else players keep apart. */
export const HUDDLE_GAP = 0.95;

const gap = (a: { x: number; z: number }, b: { x: number; z: number }) => Math.hypot(a.x - b.x, a.z - b.z);

export function startCelebration(s: MatchState, scorerId: number): Celebration | null {
  const scorer = s.players.find((p) => p.id === scorerId && !p.onBench);
  if (!scorer) return null;
  const near = (team: number, to: { x: number; z: number }) => s.players
    .filter((p) => p.team === team && !p.onBench && !p.down && p.id !== scorerId)
    .sort((a, b) => gap(a, to) - gap(b, to) || a.id - b.id);
  return {
    scorerId,
    mates: near(scorer.team, scorer).filter((p) => gap(p, scorer) < MATE_METRES).slice(0, MATES).map((p) => p.id),
    beaten: near(1 - scorer.team, s.ball).slice(0, BEATEN).map((p) => p.id),
    t: 0,
  };
}

const towards = (p: PlayerState, x: number, z: number, pace: number) => {
  const d = Math.hypot(x - p.x, z - p.z) || 1;
  return { moveX: ((x - p.x) / d) * pace, moveZ: ((z - p.z) / d) * pace, sprint: false };
};

/** What he does this tick. A pace of 0.06 only turns him on the spot. */
export function celebrationMove(p: PlayerState, s: MatchState, c: Celebration): { moveX: number; moveZ: number; sprint: boolean } {
  const scorer = s.players.find((q) => q.id === c.scorerId)!;
  if (p.id === c.scorerId) {
    if (c.t < RUN_OFF_S) {
      // Off towards the nearest of his own, swinging out to the crowd's side.
      const wing = Math.sign(p.z) || (p.id % 2 ? 1 : -1);
      const near = s.players.filter((q) => c.mates.slice(0, 3).includes(q.id));
      const n = near.length || 1;
      const mx = near.reduce((a, q) => a + q.x - p.x, 0) / n;
      const mz = near.reduce((a, q) => a + q.z - p.z, 0) / n;
      const d = Math.hypot(mx, mz) || 1;
      const to = clampInside(p.x + (mx / d) * 12, p.z + (mz / d) * 12 + wing * 5, 5);
      return towards(p, to.x, to.z, 0.85);
    }
    return towards(p, 0, 0, 0.06); // turns to face the ones coming at him
  }
  const k = c.mates.indexOf(p.id);
  if (k >= 0) {
    // Spread round the side they come from, so he is not hidden behind a ring of backs.
    const home = Math.atan2(-scorer.z, -scorer.x);
    const a = home + (k - (c.mates.length - 1) / 2) * 0.95;
    const x = scorer.x + Math.cos(a) * HUDDLE_RADIUS;
    const z = scorer.z + Math.sin(a) * HUDDLE_RADIUS;
    const d = Math.hypot(x - p.x, z - p.z);
    if (d < 0.35 && c.t > RUN_OFF_S) return towards(p, scorer.x, scorer.z, 0.06);
    return { ...towards(p, x, z, Math.min(1, 0.2 + d / 6)), sprint: d > 9 };
  }
  if (c.beaten.includes(p.id) && c.t < 3) return towards(p, s.ball.x, s.ball.z, 0.06);
  const slot = slotOf(p);
  return towards(p, ((slot % 6) - 2.5) * 14, ((slot % 3) - 1) * 24, 0.28);
}

/** In the huddle: near enough to him, and standing. */
export function inHuddle(p: PlayerState, s: MatchState, c: Celebration): boolean {
  if (c.t < RUN_OFF_S || Math.hypot(p.vx, p.vz) > 1.2) return false;
  if (p.id === c.scorerId) return true;
  const scorer = s.players.find((q) => q.id === c.scorerId);
  return c.mates.includes(p.id) && !!scorer && gap(p, scorer) < HUDDLE_RADIUS + 0.7;
}

/** Both of them in the celebration, so they may touch. */
export function celebratingTogether(c: Celebration | null | undefined, a: number, b: number): boolean {
  const on = (id: number) => id === c!.scorerId || c!.mates.includes(id);
  return !!c && on(a) && on(b);
}

