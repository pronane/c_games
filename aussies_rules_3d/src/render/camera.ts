/**
 * Broadcast camera — multiple switchable views on top of the classic high wing
 * shot, with smooth tracking, set-shot and goal-celebration modes.
 *
 * Views (cycle with C / L3 / R3):
 *   broadcast — tight TV shot, tracks the ball (players are big enough to read)
 *   wing      — the classic high wing view (what you get on Fox footy)
 *   behind    — low chase cam behind the play
 *   aerial    — high chase, behind and above the ball
 *   tactical  — near top-down view of the whole shape
 *
 * Every view moves its lens to widen for long kicks and tighten for contests, and
 * never jumps while the ball is in play: position, aim and lens are all speed-limited.
 * Mouse-wheel zoom nudges it and recentres after 3 s idle.
 */
import * as THREE from 'three';
import { FIELD, FreeKick, MatchState } from '../rules/types';
import { contestContext } from './contestContext';
import { attackGoalX, clampInside } from '../rules/field';
import { enforceFraming, SAFE_MARGIN, type FitSubject } from './framing';
import {
  createSpectatorCamState, stepSpectatorCamera, CONTROLLED_REACH, SPECTATOR_LANE,
  fitSpectatorFov, lensRise, comingDrop,
  type PlayView, type SpectatorCamState, type SpectatorPref,
  type SpectatorVec3,
} from './spectatorCamera';

/** Metres of ground shown when playing, against the same view when watching. */
const PLAY_WIDEN = 1.15;

export type CameraMode = 'broadcast' | 'setShot' | 'celebration' | 'menu';
export type ViewName = 'broadcast' | 'wing' | 'behind' | 'aerial' | 'tactical';

export const VIEW_ORDER: ViewName[] = ['broadcast', 'wing', 'behind', 'aerial', 'tactical'];

const VIEW_LABEL: Record<ViewName, string> = {
  broadcast: 'BROADCAST',
  wing: 'WING',
  behind: 'CHASE',
  aerial: 'AERIAL',
  tactical: 'TACTICAL',
};

/** The picture stays on the goal this long before it goes to the kicker. */
const STAY_ON_GOAL_S = 0.7;

/** A low, slow shot round the man who kicked the goal. */
export function celebrationShot(state: MatchState): { id: number; pos: SpectatorVec3; at: SpectatorVec3 } | null {
  const c = state.celebration;
  if (!c || c.t < STAY_ON_GOAL_S) return null;
  const p = state.players.find((q) => q.id === c.scorerId);
  if (!p) return null;
  // From one side: the others come at him from the middle of the ground, and would stand in the way.
  const home = Math.atan2(-p.z, -p.x);
  const a = home + (p.z >= 0 ? 1 : -1) * (1.25 - c.t * 0.09);
  const spot = clampInside(p.x + Math.cos(a) * 9, p.z + Math.sin(a) * 9, 1);
  return { id: c.scorerId, pos: { x: spot.x, y: 2.7, z: spot.z }, at: { x: p.x, y: 1.25, z: p.z } };
}

/** The same moment for the high television camera: it follows the kicker instead of the dead ball. */
function onTheKicker(state: MatchState): MatchState {
  const c = state.celebration;
  const p = c && c.t >= STAY_ON_GOAL_S ? state.players.find((q) => q.id === c.scorerId) : undefined;
  return p ? { ...state, ball: { ...state.ball, x: p.x, y: 1, z: p.z, vx: 0, vy: 0, vz: 0, mode: 'dead', holderId: null } } : state;
}
const CELEBRATION_WIDEN = 0.5;
/** Where the camera stands for a set shot, measured from the mark: the 8 m he walks back, and 12 m more to see all of him. */
const SET_SHOT_BACK = 20;
const SET_SHOT_HEIGHT = 3.8;

/** The views the player can pick besides the television one. `width` is metres of ground across at the ball. */
const FOLLOW: Record<Exclude<ViewName, 'broadcast'>, { back: number; y: number; ahead: number; width: number }> = {
  wing: { back: 0, y: 27, ahead: 0, width: 50 },
  behind: { back: 15.5, y: 8.5, ahead: 6, width: 27 },
  aerial: { back: 26, y: 30, ahead: 2, width: 46 },
  tactical: { back: 0, y: 88, ahead: 0, width: 133 },
};
/** How fast the camera may swing round behind the ball, radians a second. */
const SWING_RATE = 1.5;
/** Limits on its travel, metres a second. A long kick leaves the boot at about 27. */
const FOLLOW_SPEED = 45;
const FOLLOW_AIM_SPEED = 140;
/** The chase views stay this close to the boundary, in front of the stands, metres. */
const CHASE_OUTSIDE = 3;
/** Ball moved this far in one frame: it has been put somewhere else, so cut, metres. */
const CUT_METRES = 20;
/** Nothing closer to the lens than this may hold it open, metres. */
const FIT_DEPTH = 6;

export class BroadcastCamera {
  camera: THREE.PerspectiveCamera;
  mode: CameraMode = 'broadcast';
  view: ViewName = 'broadcast';
  private desired = new THREE.Vector3();
  private lookAt = new THREE.Vector3();
  private celebrationT = 0;
  private celebrationCut = -1;
  /** The set-shot picture is composed on the kicker and the goals, not on the contest round the ball. */
  private behindTheKicker(state: MatchState): boolean {
    return this.mode === 'setShot' && (!!state.freeKick?.isSetShot || this.setShotCut !== null);
  }
  private setShotCut: FreeKick | null = null;
  /** Which way the chase views look, radians, and where the ball was last frame. Null: cut on the next one. */
  private follow: { swing: number; x: number; z: number; view: ViewName } | null = null;
  private heldDistance = 0;
  private fitHold = 0;
  private shotKey = '';
  private renderedAim = new THREE.Vector3(0, 1, 0);
  readonly diagnostics = { emergencyCorrections: 0, playerExcluded: false, contextPlayers: 0, contextVisible: 0, landingVisible: false };
  private zoomOffset = 0;
  private zoomIdleT = 0;

  constructor(camera: THREE.PerspectiveCamera) {
    this.camera = camera;
    this.camera.position.set(-26, 24, FIELD.boundaryB + 23);
    this.lookAt.set(0, 1, 0);
  }

  /** Restore gameplay controls after the automatic menu director. */
  beginMatch(): void {
    this.view = 'broadcast';
    this.setMode('broadcast');
    this.zoomOffset = 0;
    this.zoomIdleT = 0;
    this.heldDistance = 0;
    this.fitHold = 0;
    this.shotKey = '';
    this.follow = null;
  }

  setMode(mode: CameraMode): void {
    if (this.mode !== mode) {
      this.celebrationT = 0;
      this.celebrationCut = -1;
      this.setShotCut = null;
      this.mode = mode;
    }
  }

  /** Cycle to the next user-selectable view. Returns the new view's label. */
  cycleView(): string {
    const i = VIEW_ORDER.indexOf(this.view);
    this.view = VIEW_ORDER[(i + 1) % VIEW_ORDER.length];
    return VIEW_LABEL[this.view];
  }

  viewLabel(): string {
    return VIEW_LABEL[this.view];
  }

  /** Mouse-wheel zoom nudge. Positive zooms out (open), negative tightens. */
  addZoom(delta: number): void {
    this.zoomOffset = THREE.MathUtils.clamp(this.zoomOffset + delta, -0.42, 0.55);
    this.zoomIdleT = 0;
  }

  /**
   * `controlled` — the player on your stick (null while spectating/attract or
   * when no live controlled player exists). The framing post-step keeps the
   * ball inside a safe NDC box; nearby selection is a secondary planning subject.
   * See framing.ts. Celebration mode is exempt (cinematic orbit).
   */
  update(
    dt: number,
    state: MatchState,
    controlled: { x: number; y: number; z: number } | null = null
  ): void {
    const b = state.ball;
    if (this.mode === 'broadcast' && this.view === 'broadcast') {
      this.updatePlay(dt, state, controlled);
      return;
    }
    this.spectatorCam = null;
    if (this.mode === 'broadcast' && this.view !== 'broadcast') {
      this.updateFollow(dt, state, this.view, controlled);
      return;
    }
    this.follow = null;

    if (this.mode === 'celebration') {
      this.celebrationT += dt;
      const party = celebrationShot(state);
      if (party) {
        // Television cuts from the goal to the man who kicked it, then moves slowly round him.
        const cut = this.celebrationCut !== party.id;
        this.celebrationCut = party.id;
        this.desired.set(party.pos.x, party.pos.y, party.pos.z);
        this.lookAt.set(party.at.x, party.at.y, party.at.z);
        this.heldDistance = 0;
        if (cut) {
          this.camera.position.copy(this.desired);
          this.renderedAim.copy(this.lookAt);
          this.camera.fov = 40;
          this.camera.updateProjectionMatrix();
        }
      }
      const side = b.x > 0 ? 1 : -1;
      const gx = side * FIELD.goalLineX;
      const ang = this.celebrationT * 0.5;
      if (!party) this.desired.set(
        gx - side * 26 + Math.sin(ang) * 18,
        14 + Math.sin(this.celebrationT * 0.8) * 2,
        Math.cos(ang) * 26
      );
      if (!party) this.lookAt.lerp(new THREE.Vector3(gx - side * 10, 3, 0), Math.min(1, dt * 2.4));
    } else {
      const goalX = attackGoalX(state.freeKick?.team ?? 0, state.ends);
      const dir = Math.sign(goalX - b.x) || 1;
      const fk = state.freeKick;
      if (fk?.isSetShot) {
        // Behind the kicker and a little to one side, looking past him at the goals.
        const len = Math.hypot(goalX - fk.markX, fk.markZ) || 1;
        const ux = (goalX - fk.markX) / len;
        const uz = -fk.markZ / len;
        const side = fk.markZ >= 0 ? 1 : -1;
        this.desired.set(fk.markX - ux * SET_SHOT_BACK - uz * 2.5 * side, SET_SHOT_HEIGHT, fk.markZ - uz * SET_SHOT_BACK + ux * 2.5 * side);
        this.lookAt.set(fk.markX + ux * 14, 2.4, fk.markZ + uz * 14);
        this.heldDistance = 0;
        if (this.setShotCut !== fk) { // a cut, then a still picture: he walks back and runs in through it
          this.setShotCut = fk;
          this.camera.position.copy(this.desired);
          this.renderedAim.copy(this.lookAt);
          this.camera.fov = 46;
          this.camera.updateProjectionMatrix();
        }
      } else if (this.setShotCut) {
        // It is on its way: stay where he kicked it from and watch it go.
        this.desired.copy(this.camera.position);
        this.lookAt.lerp(new THREE.Vector3(b.x, b.y * 0.7 + 1, b.z), Math.min(1, dt * 6));
        this.heldDistance = 0;
      } else {
        this.desired.set(b.x - dir * 16, 9.5, b.z * 0.7 + 12);
        this.lookAt.lerp(new THREE.Vector3(goalX, 2, 0), Math.min(1, dt * 1.6));
      }
    }

    // Plan a conservative fit BEFORE easing. The live ball has priority;
    // distant selection is represented by the existing offscreen arrow.
    const subjects: FitSubject[] = [
      { x: b.x, y: Math.max(b.y, 0.15), z: b.z, weight: 1.3 },
      { x: b.x, y: 0.15, z: b.z, weight: 1 },
    ];
    const context = contestContext(state);
    if (this.mode !== 'celebration' && !this.behindTheKicker(state)) {
      // Include immediate participants and the anticipated landing ground, not
      // merely the ball centre. Never fit the entire roster or remote selection.
      subjects.push({ x: context.anchor.x, y: 0.15, z: context.anchor.z, weight: 1 });
      for (const p of context.players) subjects.push({ x: p.x, y: 1, z: p.z, weight: 0.8 });
    }
    // Do not tilt up into the stands just to centre a high ball.
    if (this.mode !== 'celebration' && !this.behindTheKicker(state)) this.desired.y = Math.max(this.desired.y, b.y + 12);
    const nearby = controlled && Math.hypot(controlled.x - b.x, controlled.z - b.z) < 22;
    this.diagnostics.playerExcluded = !!controlled && !nearby;
    if (nearby && controlled) subjects.push(controlled);
    const lens = 46;
    if (Math.abs(lens - this.camera.fov) > 0.35) {
      this.camera.fov += (lens - this.camera.fov) * (1 - Math.exp(-dt * 1.6));
      this.camera.updateProjectionMatrix();
    }
    if (this.mode !== 'celebration' && !this.behindTheKicker(state)) {
      const plan = enforceFraming(this.desired, this.lookAt, this.camera.fov, this.camera.aspect, subjects, 0.60);
      if (plan) { this.desired.copy(plan.position); this.lookAt.copy(plan.lookAt); }
    }
    const key = `${this.mode}:${this.view}`;
    if (key !== this.shotKey) { this.heldDistance = 0; this.fitHold = 0; this.shotKey = key; }
    const ray = this.desired.clone().sub(this.lookAt);
    const requested = ray.length();
    if (requested > this.heldDistance) { this.heldDistance = requested; this.fitHold = 0.8; }
    else {
      this.fitHold = Math.max(0, this.fitHold - dt);
      if (!this.fitHold) this.heldDistance += (requested - this.heldDistance) * (1 - Math.exp(-dt * 0.7));
    }
    if (requested > 0.001) this.desired.copy(this.lookAt).addScaledVector(ray, this.heldDistance / requested);
    const alpha = 1 - Math.exp(-dt * 3.2);
    this.camera.position.lerp(this.desired, alpha);
    this.renderedAim.lerp(this.lookAt, alpha);
    // Recover the same immediate context as the planner after easing;
    // otherwise a moving landing point can leave the rendered frame.
    // Ordinary travel uses the wider predictive planning region above.
    if (this.mode !== 'celebration' && !this.behindTheKicker(state)) {
      const emergency = enforceFraming(this.camera.position, this.renderedAim,
        this.camera.fov, this.camera.aspect, subjects, SAFE_MARGIN);
      if (emergency) {
        this.camera.position.copy(emergency.position);
        this.renderedAim.copy(emergency.lookAt);
        this.diagnostics.emergencyCorrections++;
      }
    }
    this.camera.lookAt(this.renderedAim);
    this.camera.updateMatrixWorld(true);
    this.recordVisible(state);
  }

  /**
   * Wing, chase, aerial and tactical. The ball is always in the picture; the landing spot, the men in
   * the contest and the player on the stick are eased into it by the lens. Nothing here moves the
   * camera to make them fit: that threw it up to 58 m in one frame as a kick rose past head height.
   */
  private updateFollow(dtIn: number, state: MatchState, view: Exclude<ViewName, 'broadcast'>, controlled: { x: number; y: number; z: number } | null): void {
    const dt = THREE.MathUtils.clamp(dtIn, 0, 0.25);
    const b = state.ball;
    const shot = FOLLOW[view];
    this.zoomIdleT += dt;
    if (this.zoomIdleT > 3) this.zoomOffset *= Math.exp(-dt * 1.5);
    const cut = !this.follow || this.follow.view !== view || Math.hypot(b.x - this.follow.x, b.z - this.follow.z) > CUT_METRES;
    const speed = Math.hypot(b.vx, b.vz);
    let swing = this.follow?.swing ?? (speed > 2 ? Math.atan2(b.vz, b.vx) : b.x > 0 ? Math.PI : 0);
    if (speed > 2) {
      const turn = Math.atan2(Math.sin(Math.atan2(b.vz, b.vx) - swing), Math.cos(Math.atan2(b.vz, b.vx) - swing));
      swing += THREE.MathUtils.clamp(turn * Math.min(1, dt * 3), -SWING_RATE * dt, SWING_RATE * dt);
    }
    this.follow = { swing, x: b.x, z: b.z, view };
    const ux = Math.cos(swing);
    const uz = Math.sin(swing);
    // Do not tilt up into the stands just to centre a high ball.
    const y = view === 'tactical' ? shot.y + b.y : Math.max(shot.y, b.y + 12);
    if (view === 'wing') {
      const wing = SPECTATOR_LANE;
      this.desired.set(THREE.MathUtils.clamp(b.x * 0.85, -wing.x, wing.x), y, THREE.MathUtils.clamp(86 + b.z * 0.06, wing.zMin, wing.zMax));
      this.lookAt.set(b.x, 1 + b.y * 0.45, b.z - 6 * THREE.MathUtils.clamp((b.z - 45) / 25, 0, 1));
    } else if (view === 'tactical') {
      // Closer to the ball across the ground than along it: the picture is wide but not tall.
      this.desired.set(b.x * 0.55, y, b.z * 0.62 + 3);
      this.lookAt.set(b.x * 0.55, 0, b.z * 0.62);
    } else {
      const spot = clampInside(b.x - ux * shot.back, b.z - uz * shot.back, -CHASE_OUTSIDE);
      this.desired.set(spot.x, y, spot.z);
      this.lookAt.set(b.x + ux * shot.ahead, 1 + b.y * 0.45, b.z + uz * shot.ahead);
    }
    const towards = (from: THREE.Vector3, to: THREE.Vector3, rate: number, most: number) => {
      const step = to.clone().sub(from).multiplyScalar(1 - Math.exp(-rate * dt));
      from.add(step.clampLength(0, most * dt));
    };
    if (cut) {
      this.camera.position.copy(this.desired);
      this.renderedAim.copy(this.lookAt);
    } else {
      towards(this.camera.position, this.desired, 3.5, FOLLOW_SPEED);
      towards(this.renderedAim, this.lookAt, 6, FOLLOW_AIM_SPEED);
    }
    const pos = this.camera.position;
    const aim = this.renderedAim;
    const aspect = this.camera.aspect;
    const ball = [{ x: b.x, y: Math.max(b.y, 0.15), z: b.z }, { x: b.x, y: 0.15, z: b.z }];
    const nearby = !!controlled && Math.hypot(controlled.x - b.x, controlled.z - b.z) < CONTROLLED_REACH;
    const looking = aim.clone().sub(pos).normalize();
    const drop = comingDrop(state) ?? contestContext(state).anchor;
    const wanted = [
      { x: drop.x, y: 0.15, z: drop.z },
      ...contestContext(state).players.map((p) => ({ x: p.x, y: 1, z: p.z })),
      ...(nearby && controlled ? [controlled] : []),
    ].filter((p) => new THREE.Vector3(p.x, p.y, p.z).sub(pos).dot(looking) > FIT_DEPTH);
    const width = shot.width * (1 + this.zoomOffset);
    const lens = THREE.MathUtils.clamp(THREE.MathUtils.radToDeg(2 * Math.atan(width / aspect / 2 / pos.distanceTo(aim))), 9, 70);
    const want = Math.max(lens, Math.min(75, fitSpectatorFov(pos, aim, wanted, aspect, 0.72, 0.72)));
    let fov = this.camera.fov;
    if (cut) fov = want;
    else if (want > fov) fov = lensRise(fov, want, dt);
    else fov += (want - fov) * (1 - Math.exp(-0.7 * dt));
    fov = Math.max(fov, fitSpectatorFov(pos, aim, ball, aspect, 0.76, 0.76));
    if (Math.abs(fov - this.camera.fov) > 0.001) {
      this.camera.fov = fov;
      this.camera.updateProjectionMatrix();
    }
    this.camera.lookAt(aim);
    this.camera.updateMatrixWorld(true);
    this.diagnostics.playerExcluded = !!controlled && !nearby;
    this.recordVisible(state);
  }

  private recordVisible(state: MatchState): void {
    const context = contestContext(state);
    const visible = (x: number, y: number, z: number) => {
      const p = new THREE.Vector3(x, y, z).project(this.camera);
      return Number.isFinite(p.x) && Math.abs(p.x) <= 0.9 && Math.abs(p.y) <= 0.9 && Math.abs(p.z) <= 1;
    };
    this.diagnostics.contextPlayers = context.players.length;
    this.diagnostics.contextVisible = context.players.filter((p) => visible(p.x, 1, p.z)).length;
    this.diagnostics.landingVisible = visible(context.anchor.x, 0.15, context.anchor.z);
  }

  private spectatorCam: SpectatorCamState | null = null;
  /** Who the player's kick would go to, -1 when he has no ball or no one to find. */
  kickTargetId = -1;

  /**
   * #1032/#1033 spectator camera: smooth context-following pose inside the
   * safe TV lane (see spectatorCamera.ts). Unlike update() this never runs
   * enforceFraming post-ease snapping, so no emergency corrections and no
   * hard cuts; the lens fit at the final pose keeps ball + anchor framed.
   */
  updateSpectator(dt: number, state: MatchState, pref: SpectatorPref = 'auto', play: PlayView = {}): void {
    if (!this.spectatorCam) {
      const p = this.camera.position;
      const clampN = (v: number, lo: number, hi: number) => Math.min(hi, Math.max(lo, v));
      this.spectatorCam = createSpectatorCamState({
        pos: {
          x: clampN(p.x, -SPECTATOR_LANE.x, SPECTATOR_LANE.x),
          y: clampN(p.y, SPECTATOR_LANE.yMin, SPECTATOR_LANE.yMax),
          z: clampN(p.z, SPECTATOR_LANE.zMin, SPECTATOR_LANE.zMax),
        },
        aim: {
          x: clampN(this.renderedAim.x, -83, 83),
          y: clampN(this.renderedAim.y, 0.5, 4),
          z: clampN(this.renderedAim.z, -71, 71),
        },
        fov: this.camera.fov > 5 ? this.camera.fov : 24,
      });
    }
    // A player's own camera has its shot of the kicker already, and otherwise never leaves the ball.
    const watched = play.strict ? state : onTheKicker(state);
    if (watched !== state) play = { widen: CELEBRATION_WIDEN };
    const pose = stepSpectatorCamera(this.spectatorCam, watched, dt, pref, this.camera.aspect, play);
    this.camera.position.set(pose.pos.x, pose.pos.y, pose.pos.z);
    this.renderedAim.set(pose.aim.x, pose.aim.y, pose.aim.z);
    if (Math.abs(pose.fov - this.camera.fov) > 0.01) {
      this.camera.fov = pose.fov;
      this.camera.updateProjectionMatrix();
    }
    this.camera.lookAt(this.renderedAim);
    this.camera.updateMatrixWorld(true);
    this.diagnostics.playerExcluded = false;
    this.recordVisible(state);
  }

  /**
   * The default view when playing: the television camera watched matches use, a little wider so there
   * is somewhere to pass, and keeping the player on the stick in the picture near the ball.
   */
  private updatePlay(dt: number, state: MatchState, controlled: { x: number; y: number; z: number } | null): void {
    const t = this.kickTargetId >= 0 ? state.players.find((p) => p.id === this.kickTargetId) : undefined;
    this.zoomIdleT += dt;
    if (this.zoomIdleT > 3) this.zoomOffset *= Math.exp(-dt * 1.5);
    // Coming from the menu or another view: cut straight to the play.
    if (!this.spectatorCam) this.spectatorCam = createSpectatorCamState();
    this.updateSpectator(dt, state, 'auto', { controlled, strict: true, target: t ? { x: t.x, z: t.z } : null, widen: PLAY_WIDEN * (1 + this.zoomOffset) });
    this.diagnostics.playerExcluded = !!controlled
      && Math.hypot(controlled.x - state.ball.x, controlled.z - state.ball.z) >= CONTROLLED_REACH;
    this.lookAt.copy(this.renderedAim);
  }

  /** Slight zoom toward goal for set shots. */
  focusGoal(team: 0 | 1): void {
    void team;
    this.setMode('setShot');
  }

  /** Apply an instant-replay camera pose directly without touching live sim state. */
  applyReplayPose(pos: [number, number, number], target: [number, number, number], fovy: number): void {
    if (Math.abs(fovy - this.camera.fov) > 0.25) {
      this.camera.fov = fovy;
      this.camera.updateProjectionMatrix();
    }
    this.camera.position.set(pos[0], pos[1], pos[2]);
    this.renderedAim.set(target[0], target[1], target[2]);
    this.camera.lookAt(this.renderedAim);
    this.camera.updateMatrixWorld(true);
  }
}
