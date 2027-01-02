/**
 * Pure spectator context camera planner (#1032/#1033).
 *
 * Chooses one of five named context states from the live match state and
 * smooth-damps a pose inside a provably safe TV lane:
 *   |pos.x| <= 68, pos.y in [18,34], pos.z in [82,92]
 * That is the open air above the near lower tier (7 m high at z = 90) and in
 * front of the upper tier (from z = 105), where a main broadcast camera sits. From
 * there a sightline to anywhere on the ground passes over the dugout canopies
 * (|z| 76..81, 3.8 m high). The lens is set by how many metres of ground to show
 * at the action, so players keep their size on screen from wing to wing. A
 * closed-form fit at the FINAL damped pose guarantees the ball always projects
 * inside NDC |0.78|; the contest and its players are eased into the picture as the
 * ball nears them.
 *
 * Reads MatchState only; never calls MatchSim.update and never writes state.
 * Deterministic: same state sequence + dt sequence => same pose sequence.
 */
import { FIELD, type MatchState } from '../rules/types';
import { attackGoalX, attackerAt, clampInside } from '../rules/field';
import { predictDrop } from '../sim/ball';
import { contestContext } from './contestContext';

export type SpectatorContextName =
  | 'tactical-wide'
  | 'broadcast-follow'
  | 'close-contest'
  | 'goal-restart'
  | 'replay-cutaway';

export type SpectatorPref = 'auto' | 'broadcast' | 'tactical' | 'close action';

export const SPECTATOR_PREFS: SpectatorPref[] = ['auto', 'broadcast', 'tactical', 'close action'];

export function nextSpectatorPref(pref: SpectatorPref): SpectatorPref {
  const i = SPECTATOR_PREFS.indexOf(pref);
  return SPECTATOR_PREFS[(i + 1) % SPECTATOR_PREFS.length];
}

export interface SpectatorVec3 { x: number; y: number; z: number }

export interface SpectatorCamState {
  pos: SpectatorVec3;
  aim: SpectatorVec3;
  fov: number;
  context: SpectatorContextName;
  dwell: number;
  inited: boolean;
  /** Ball position last frame, to notice a restart elsewhere on the ground. */
  ball?: { x: number; z: number };
  /** How far the picture is leaning from the ball, for a match with a human in it. */
  lean?: { x: number; z: number };
}

export function createSpectatorCamState(seed?: { pos: SpectatorVec3; aim: SpectatorVec3; fov: number }): SpectatorCamState {
  return {
    pos: seed ? { ...seed.pos } : { x: 0, y: 25, z: 86 },
    aim: seed ? { ...seed.aim } : { x: 0, y: 1, z: 0 },
    fov: seed ? seed.fov : 24,
    context: 'broadcast-follow',
    dwell: 0,
    inited: !!seed,
  };
}

/** Context point in sim coords: ball carrier when held, else contest landing anchor. */
export function spectatorAnchor(state: MatchState): { x: number; z: number } {
  const b = state.ball;
  if (b.mode === 'held' && b.holderId != null) {
    const p = state.players.find((pl) => pl.id === b.holderId);
    if (p && !p.onBench) return { x: p.x, z: p.z };
  }
  const ctx = contestContext(state);
  return { x: ctx.anchor.x, z: ctx.anchor.z };
}

/**
 * Auto context policy (never returns 'replay-cutaway' during live play):
 * restarts/score scenes -> goal-restart; long flight -> tactical-wide;
 * tight clusters and goalmouth scrambles -> close-contest; else broadcast-follow.
 */
export function chooseSpectatorContext(state: MatchState): Exclude<SpectatorContextName, 'replay-cutaway'> {
  const b = state.ball;
  switch (state.phase) {
    case 'centreBallUp':
    case 'ballUp':
    case 'throwIn':
    case 'kickIn':
    case 'scoreCelebration':
      return 'goal-restart';
    case 'freeKick': {
      const gx = attackGoalX(state.freeKick?.team ?? attackerAt(b.x, state.ends), state.ends);
      return Math.hypot(b.x - gx, b.z) < FIELD.arcRadius ? 'goal-restart' : 'broadcast-follow';
    }
    default: break;
  }
  if (b.mode !== 'held' && (b.y > 3.5 || Math.hypot(b.vx, b.vz) > 18)) return 'tactical-wide';
  if (Math.abs(b.x) > FIELD.goalLineX - 18 && Math.abs(b.z) <= 30) return 'close-contest';
  const ctx = contestContext(state);
  const tight = ctx.players.filter(
    (p) => Math.hypot(p.x - ctx.anchor.x, p.z - ctx.anchor.z) <= 11,
  ).length;
  if (tight >= 3) return 'close-contest';
  return 'broadcast-follow';
}

/** Camera height, metres of ground across the frame at the action, anchor weight. */
interface ModeParams { y: number; width: number; wAnchor: number }
const MODE_PARAMS: Record<SpectatorContextName, ModeParams> = {
  // Heights are close together and the widths moderate, so a change of context is a slow drift
  // of the lens and not a zoom.
  'tactical-wide': { y: 31, width: 35, wAnchor: 0.44 },
  'broadcast-follow': { y: 30, width: 30, wAnchor: 0.3 },
  'close-contest': { y: 30, width: 28, wAnchor: 0.22 },
  'goal-restart': { y: 30, width: 31, wAnchor: 0.3 },
  'replay-cutaway': { y: 30, width: 32, wAnchor: 0.35 },
};

/** Players this close to the contest, in metres, are always kept in the picture. */
export const FRAMED_CONTEST_RADIUS = 7;
/** The landing spot joins the picture once the ball is this close to it, in metres. */
export const FRAMED_DROP_DISTANCE = 14;

/** A ball that moves this far in one frame has been put somewhere else, metres. */
const BALL_CUT_DISTANCE = 20;

/** Furthest the picture may be centred from the ball, metres. */
const MAX_LOOK_AHEAD = 7;

/** The box the camera lives in; see the note at the top. */
export const SPECTATOR_LANE = { x: 68, yMin: 18, yMax: 34, zMin: 82, zMax: 92 } as const;

const clamp = (v: number, lo: number, hi: number) => Math.min(hi, Math.max(lo, v));

type V3 = SpectatorVec3;
const sub = (a: V3, b: V3): V3 => ({ x: a.x - b.x, y: a.y - b.y, z: a.z - b.z });
const dot = (a: V3, b: V3) => a.x * b.x + a.y * b.y + a.z * b.z;
const cross = (a: V3, b: V3): V3 => ({
  x: a.y * b.z - a.z * b.y, y: a.z * b.x - a.x * b.z, z: a.x * b.y - a.y * b.x,
});
const norm = (a: V3): V3 => {
  const l = Math.hypot(a.x, a.y, a.z);
  return l > 1e-6 ? { x: a.x / l, y: a.y / l, z: a.z / l } : { x: 0, y: -1, z: 0 };
};

/** Closed-form vertical FOV fitting every point within |ndc.x|<=mx, |ndc.y|<=my. */
export function fitSpectatorFov(
  pos: V3, aim: V3, pts: readonly V3[], aspect: number, mx: number, my: number,
): number {
  const F = norm(sub(aim, pos));
  let R = cross(F, { x: 0, y: 1, z: 0 });
  if (Math.hypot(R.x, R.y, R.z) < 0.05) R = { x: 1, y: 0, z: 0 };
  R = norm(R);
  const U = norm(cross(R, F));
  let needTan = 0;
  for (const p of pts) {
    const v = sub(p, pos);
    const zc = dot(v, F);
    if (zc < 1) return 105;
    needTan = Math.max(
      needTan,
      Math.abs(dot(v, U)) / (zc * my),
      Math.abs(dot(v, R)) / (zc * mx * aspect),
    );
  }
  return clamp((2 * Math.atan(needTan) * 180) / Math.PI, 5, 105);
}

/** The lens opens by at most this share of itself each second, so a long kick is a quick zoom and never a jump. */
const LENS_OPEN_RATE = 4.5;
/** Open the lens towards `want`, eased and never in one frame. */
export function lensRise(fov: number, want: number, dt: number): number {
  return Math.min(fov + (want - fov) * (1 - Math.exp(-9 * dt)), fov * Math.exp(LENS_OPEN_RATE * dt));
}

/**
 * Where a kick will come down, from the moment the leg swings, so the lens can start to open before the
 * ball is up. Null when no kick is on its way. Only for looking ahead: the contest is still judged on
 * `contestContext`.
 */
export function comingDrop(state: MatchState): { x: number; z: number } | null {
  const b = state.ball;
  if (b.mode === 'loose') return b.y > 2 || b.vy > 3 ? clampInside(predictDrop(b).x, predictDrop(b).z, 2) : null;
  const w = b.mode === 'held' ? state.players.find((p) => p.id === b.holderId)?.disposalWindup : null;
  if (!w || w.kind !== 'kick') return null;
  const length = 8 + w.power * 52; // as launchKick
  const aim = Math.hypot(w.aimX, w.aimZ) || 1;
  return clampInside(b.x + (w.aimX / aim) * length, b.z + (w.aimZ / aim) * length, 2);
}

/** How far out a man is seen coming, metres. The contest itself is everyone within 18 m. */
const ARRIVING = 20;
/** The men running in who are about to join the contest, so the lens has them before they count. */
function arriving(state: MatchState, anchor: { x: number; z: number }) {
  return state.players.filter((p) => !p.onBench && Math.hypot(p.x - anchor.x, p.z - anchor.z) <= ARRIVING
    && (anchor.x - p.x) * p.vx + (anchor.z - p.z) * p.vz > 0)
    .sort((a, b) => Math.hypot(a.x - anchor.x, a.z - anchor.z) - Math.hypot(b.x - anchor.x, b.z - anchor.z))
    .slice(0, 5);
}

/** Extras for a match with a human in it. */
export interface PlayView {
  /** The player on the stick. Kept in the picture while he is within reach of the ball. */
  controlled?: { x: number; y: number; z: number } | null;
  /** Someone has to act on this picture: hold the landing spot and every man near it, always. */
  strict?: boolean;
  /** Multiplies the metres of ground shown. */
  widen?: number;
  /** Where his kick would go: with the ball in hand the picture leans that way. */
  target?: { x: number; z: number } | null;
  /**
   * Goal celebration: ease toward the scorer without rewriting the ball.
   * Rewriting the ball looked like a restart and cut the camera up to 19 m.
   */
  celebrate?: { x: number; y: number; z: number } | null;
}
/** Furthest the picture leans towards the man he would kick to, metres. */
const TARGET_LEAN = 14;
/** Beyond this many metres from the ball the off-screen arrow stands in for the controlled player. */
export const CONTROLLED_REACH = 22;

/**
 * Advance the damped spectator camera one frame. Presentation-only state `s`
 * is updated in place and returned. Goal-restart entry/exit is immediate;
 * other switches wait out a 0.5 s minimum dwell. Switching only changes the damped
 * destination; the one cut is when the ball is carried elsewhere for a restart.
 */
export function stepSpectatorCamera(
  s: SpectatorCamState,
  state: MatchState,
  dtIn: number,
  pref: SpectatorPref = 'auto',
  aspect = 16 / 9,
  play: PlayView = {},
): SpectatorCamState {
  const dt = clamp(dtIn, 0, 0.25);
  const b = state.ball;
  const want: SpectatorContextName =
    pref === 'broadcast' ? 'broadcast-follow'
    : pref === 'tactical' ? 'tactical-wide'
    : pref === 'close action' ? 'close-contest'
    : chooseSpectatorContext(state);
  // The ball is carried back to the middle after a goal: cut to it, as television does, instead
  // of throwing the lens open to hold both places.
  if (s.ball && Math.hypot(b.x - s.ball.x, b.z - s.ball.z) > BALL_CUT_DISTANCE) { s.inited = false; s.lean = undefined; }
  s.ball = { x: b.x, z: b.z };
  let ctx: SpectatorContextName;
  if (!s.inited) ctx = want;
  else if (want === 'goal-restart' || s.context === 'goal-restart') ctx = want;
  else if (s.dwell < 0.5) ctx = s.context;
  else ctx = want;
  if (ctx !== s.context) { s.context = ctx; s.dwell = 0; } else { s.dwell += dt; }

  const anchor = spectatorAnchor(state);
  const leadX = clamp(b.vx * 0.6, -18, 18);
  const leadZ = clamp(b.vz * 0.6, -18, 18);
  const w = MODE_PARAMS[s.context].wAnchor;
  // Look ahead of the ball, but never so far that the lens has to jump open to keep it.
  let aheadX = (anchor.x - b.x) * w + leadX * 0.5;
  let aheadZ = (anchor.z - b.z) * w + leadZ * 0.5;
  if (play.target) {
    const tx = play.target.x - b.x;
    const tz = play.target.z - b.z;
    const far = Math.hypot(tx, tz) || 1;
    const lean = Math.min(TARGET_LEAN, far * 0.45);
    aheadX = (tx / far) * lean;
    aheadZ = (tz / far) * lean;
  } else if (play.celebrate) {
    // Stay on the real ball for cut detection; lean toward the scorer.
    aheadX = (play.celebrate.x - b.x) * 0.55;
    aheadZ = (play.celebrate.z - b.z) * 0.55;
  } else if (play.controlled) {
    // Without it, he needs to see the ball and himself: settle between the two.
    const mx = play.controlled.x - b.x;
    const mz = play.controlled.z - b.z;
    const far = Math.hypot(mx, mz);
    if (far > 6 && far < CONTROLLED_REACH + 8) { aheadX = mx * 0.4; aheadZ = mz * 0.4; }
  }
  // Eased, so the picture does not swing each time he looks at someone else.
  s.lean ??= { x: aheadX, z: aheadZ };
  const ease = 1 - Math.exp(-3 * dt);
  s.lean.x += (aheadX - s.lean.x) * ease;
  s.lean.z += (aheadZ - s.lean.z) * ease;
  if (play.strict) { aheadX = s.lean.x; aheadZ = s.lean.z; }
  const ahead = Math.hypot(aheadX, aheadZ);
  const most = play.celebrate ? 28 : play.strict ? TARGET_LEAN : MAX_LOOK_AHEAD;
  if (ahead > most) { aheadX *= most / ahead; aheadZ *= most / ahead; }
  const tgt2 = clampInside(clamp(b.x + aheadX, -84, 84), clamp(b.z + aheadZ, -68, 68), 2);
  // Near the camera-side wing, aim a little infield: more ground, less dugout roof.
  const nearWing = clamp((tgt2.z - 45) / 25, 0, 1);
  const base = MODE_PARAMS[s.context];
  // The extra width when playing shrinks away on the near wing, where it would only add dugout roof.
  const params = { ...base, width: base.width * (1 + ((play.widen ?? 1) - 1) * (1 - nearWing)) };
  const desAim: V3 = { x: tgt2.x, y: clamp(0.9 + b.y * 0.45, 0.9, 7), z: tgt2.z - 6 * nearWing };
  const desPos: V3 = {
    // Ride along with play, so the ground stays square to the picture from end to end.
    x: clamp(tgt2.x * 0.88 + leadX * 0.2, -SPECTATOR_LANE.x, SPECTATOR_LANE.x),
    y: params.y,
    z: clamp(86 + tgt2.z * 0.06, SPECTATOR_LANE.zMin, SPECTATOR_LANE.zMax),
  };
  const lensFor = (pos: V3, at: V3) => clamp(
    (2 * Math.atan(params.width / aspect / 2 / Math.max(1, Math.hypot(pos.x - at.x, pos.y - at.y, pos.z - at.z))) * 180) / Math.PI,
    9, 60,
  );

  const fresh = !s.inited;
  if (fresh) {
    s.pos = { ...desPos };
    s.aim = { ...desAim };
    s.fov = lensFor(s.pos, s.aim);
    s.inited = true;
    s.dwell = 0;
  } else {
    const aPos = 1 - Math.exp(-3.5 * dt);
    const aAim = 1 - Math.exp(-6 * dt);
    // Speed-capped exponential damp: when the anchor jumps (possession change,
    // predicted landing), the camera pans fast but bounded — never a cut.
    const capped = (from: V3, to: V3, alpha: number, maxSpeed: number): V3 => {
      const step = { x: (to.x - from.x) * alpha, y: (to.y - from.y) * alpha, z: (to.z - from.z) * alpha };
      const len = Math.hypot(step.x, step.y, step.z);
      const maxStep = maxSpeed * dt;
      const k = len > maxStep && len > 1e-9 ? maxStep / len : 1;
      return { x: from.x + step.x * k, y: from.y + step.y * k, z: from.z + step.z * k };
    };
    const np = capped(s.pos, desPos, aPos, 45);
    s.pos = {
      x: clamp(np.x, -SPECTATOR_LANE.x, SPECTATOR_LANE.x),
      y: clamp(np.y, SPECTATOR_LANE.yMin, SPECTATOR_LANE.yMax),
      z: clamp(np.z, SPECTATOR_LANE.zMin, SPECTATOR_LANE.zMax),
    };
    const na = capped(s.aim, desAim, aAim, 140);
    s.aim = {
      x: clamp(na.x, -83, 83),
      y: clamp(na.y, 0.5, 7),
      z: clamp(na.z, -71, 71),
    };
  }

  const pts: V3[] = [
    { x: b.x, y: Math.max(b.y, 0.15), z: b.z },
  ];
  // A long kick is followed on the ball, with the picture leading towards the drop. Fitting both
  // ends of a 50 m kick at once turned every player into a speck and then zoomed back in.
  // A player has to run to it, so for him the landing spot is always in.
  const contestNear = play.strict || Math.hypot(b.x - anchor.x, b.z - anchor.z) <= FRAMED_DROP_DISTANCE;
  if (contestNear) pts.push({ x: anchor.x, y: 0.5, z: anchor.z });
  // Only the players in the contest itself hold the lens open. Holding it open for anyone within
  // 18 m made every player small and the zoom hunt as men drifted in and out of range.
  if (contestNear) for (const p of contestContext(state).players) {
    if (play.strict || Math.hypot(p.x - anchor.x, p.z - anchor.z) <= FRAMED_CONTEST_RADIUS) pts.push({ x: p.x, y: 1, z: p.z });
  }
  const coming = play.strict ? comingDrop(state) : null;
  if (coming) pts.push({ x: coming.x, y: 0.5, z: coming.z });
  if (play.strict) for (const p of arriving(state, anchor)) pts.push({ x: p.x, y: 1, z: p.z });
  if (play.strict && b.y < 6) pts.push({ x: b.x, y: 0.15, z: b.z }); // the ground under a high ball
  if (play.celebrate) pts.push({ x: play.celebrate.x, y: play.celebrate.y, z: play.celebrate.z });
  const mine = play.controlled;
  if (mine && Math.hypot(mine.x - b.x, mine.z - b.z) < CONTROLLED_REACH) pts.push({ x: mine.x, y: mine.y, z: mine.z });
  // Ease out early, towards a looser fit, so the hard limit below rarely bites.
  // Tighten slowly: a lens that hunts in and out is worse than a wide one.
  const want2 = Math.max(lensFor(s.pos, s.aim), fitSpectatorFov(s.pos, s.aim, pts, aspect, 0.62, play.strict ? 0.72 : 0.6));
  // A small slack before tightening, so the lens rests between moves instead of always creeping.
  const slack = play.strict ? 0.965 : 0.91;
  if (play.strict && want2 > s.fov) s.fov = fresh ? want2 : lensRise(s.fov, want2, dt);
  else if (want2 > s.fov) s.fov += (want2 - s.fov) * (1 - Math.exp(-5 * dt));
  else if (want2 < s.fov * slack) s.fov += (want2 / slack - s.fov) * (1 - Math.exp(-0.7 * dt));
  // Only the ball is a hard limit; the contest is brought in by the easing above.
  s.fov = Math.max(s.fov, fitSpectatorFov(s.pos, s.aim, pts.slice(0, 1), aspect, play.strict ? 0.77 : 0.78, 0.76));
  return s;
}
