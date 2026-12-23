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
 * closed-form fit at the FINAL damped pose guarantees the ball and context
 * anchor/contest players project inside NDC |0.78|.
 *
 * Reads MatchState only; never calls MatchSim.update and never writes state.
 * Deterministic: same state sequence + dt sequence => same pose sequence.
 */
import { FIELD, type MatchState } from '../rules/types';
import { attackGoalX, clampInside } from '../rules/field';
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
      const gx = attackGoalX(state.freeKick?.team ?? (b.x >= 0 ? 0 : 1));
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
  'tactical-wide': { y: 30, width: 46, wAnchor: 0.44 },
  'broadcast-follow': { y: 25, width: 36, wAnchor: 0.3 },
  'close-contest': { y: 23, width: 29, wAnchor: 0.22 },
  'goal-restart': { y: 25, width: 38, wAnchor: 0.3 },
  'replay-cutaway': { y: 26, width: 40, wAnchor: 0.35 },
};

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

/**
 * Advance the damped spectator camera one frame. Presentation-only state `s`
 * is updated in place and returned. Goal-restart entry/exit is immediate;
 * other switches wait out a 0.5 s minimum dwell (no cut ever: switching only
 * changes the damped destination).
 */
export function stepSpectatorCamera(
  s: SpectatorCamState,
  state: MatchState,
  dtIn: number,
  pref: SpectatorPref = 'auto',
  aspect = 16 / 9,
): SpectatorCamState {
  const dt = clamp(dtIn, 0, 0.25);
  const b = state.ball;
  const want: SpectatorContextName =
    pref === 'broadcast' ? 'broadcast-follow'
    : pref === 'tactical' ? 'tactical-wide'
    : pref === 'close action' ? 'close-contest'
    : chooseSpectatorContext(state);
  let ctx: SpectatorContextName;
  if (!s.inited) ctx = want;
  else if (want === 'goal-restart' || s.context === 'goal-restart') ctx = want;
  else if (s.dwell < 0.5) ctx = s.context;
  else ctx = want;
  if (ctx !== s.context) { s.context = ctx; s.dwell = 0; } else { s.dwell += dt; }

  const params = MODE_PARAMS[s.context];
  const anchor = spectatorAnchor(state);
  const leadX = clamp(b.vx * 0.6, -18, 18);
  const leadZ = clamp(b.vz * 0.6, -18, 18);
  const w = params.wAnchor;
  const tgt2 = clampInside(
    clamp(b.x * (1 - w) + anchor.x * w + leadX * 0.5, -80, 80),
    clamp(b.z * (1 - w) + anchor.z * w + leadZ * 0.5, -68, 68),
    2,
  );
  // Near the camera-side wing, aim a little infield: more ground, less dugout roof.
  const nearWing = clamp((tgt2.z - 45) / 25, 0, 1);
  const desAim: V3 = { x: tgt2.x, y: clamp(0.9 + b.y * 0.12, 0.9, 3), z: tgt2.z - 6 * nearWing };
  const desPos: V3 = {
    // Pan more than track, as a gantry camera does.
    x: clamp(tgt2.x * 0.7 + leadX * 0.2, -SPECTATOR_LANE.x, SPECTATOR_LANE.x),
    y: params.y,
    z: clamp(86 + tgt2.z * 0.06, SPECTATOR_LANE.zMin, SPECTATOR_LANE.zMax),
  };
  const lensFor = (pos: V3, at: V3) => clamp(
    (2 * Math.atan(params.width / aspect / 2 / Math.max(1, Math.hypot(pos.x - at.x, pos.y - at.y, pos.z - at.z))) * 180) / Math.PI,
    9, 60,
  );

  if (!s.inited) {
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
      y: clamp(na.y, 0.5, 4),
      z: clamp(na.z, -71, 71),
    };
  }

  const pts: V3[] = [
    { x: b.x, y: Math.max(b.y, 0.15), z: b.z },
    { x: anchor.x, y: 0.5, z: anchor.z },
  ];
  for (const p of contestContext(state).players) pts.push({ x: p.x, y: 1, z: p.z });
  // Ease out early, towards a looser fit, so the hard limit below rarely bites.
  // Tighten slowly: a lens that hunts in and out is worse than a wide one.
  const want2 = Math.max(lensFor(s.pos, s.aim), fitSpectatorFov(s.pos, s.aim, pts, aspect, 0.62, 0.6));
  s.fov += (want2 - s.fov) * (1 - Math.exp(-(want2 > s.fov ? 5 : 1.1) * dt));
  s.fov = Math.max(s.fov, fitSpectatorFov(s.pos, s.aim, pts, aspect, 0.78, 0.76));
  return s;
}
