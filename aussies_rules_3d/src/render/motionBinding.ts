/**
 * MotionBinding — drives a skinned player with the Arena Motion Engine.
 *
 * The engine owns clip selection and phase; three.js only renders the pose.
 * Every GLB clip gets one AnimationAction, `paused` so the mixer applies the
 * engine-computed pose instead of advancing its own clock. During a crossfade
 * the outgoing and incoming clips are weighted (1-blend, blend).
 */
import * as THREE from 'three';
import { CHEST_MARK_CLIP, MARK_CLIPS, ownedClip } from '../motion/ownedClips';
import { RunningLegs, clipPhaseOffsets } from './runningLegs';
import { wrapPhase } from '../motion/runGait';
import { GLTFLoader, type GLTF } from 'three/addons/loaders/GLTFLoader.js';
import {
  MotionDatabase,
  MotionEngine,
  applySidecarToClipMeta,
  computeReleasePhase,
  effectiveContactFraction,
  initialMotionState,
  initialPhase,
  parseClipManifest,
  parseLearnedModel,
  parseMotionSidecar,
  type BallState,
  type ClipMeta,
  type MatchMode,
  type PlayerIntent,
} from '../motion';
import {
  createPlantSide,
  updatePlantSide,
  solveTwoBoneIK,
  MAX_REACH_FACTOR,
  type PlantSide,
} from '../motion/legIk';

export interface MotionAssets {
  engine: MotionEngine;
  meta: Map<string, ClipMeta>;
  /** Clips that come with the assets instead of the squad file. */
  moves?: readonly THREE.AnimationClip[];
}

let cached: Promise<MotionAssets | null> | null = null;

/** Fetch and parse the baked AFL motion assets once. Returns null on any
 * failure so callers can fall back to the legacy animation path. */
export function loadMotionAssets(): Promise<MotionAssets | null> {
  if (!cached) {
    cached = (async () => {
      try {
        const [manifestJson, featuresJson] = await Promise.all([
          fetch('./assets/afl_motion.json').then((r) =>
            r.ok ? r.json() : Promise.reject(new Error(`afl_motion.json HTTP ${r.status}`))),
          fetch('./assets/afl_motion_features.json').then((r) =>
            r.ok ? r.json() : Promise.reject(new Error(`afl_motion_features.json HTTP ${r.status}`))),
        ]);
        let clips = parseClipManifest(manifestJson);
        /* #921 optional Sprite Forge sidecar: gradual per-clip migration over
         * the afl_motion.json manifest. Absent sidecar = fallback (fine);
         * invalid sidecar = rejected wholesale (never partial) + fallback. */
        try {
          const sidecarResp = await fetch('./assets/afl_player.motion.json');
          if (sidecarResp.ok) {
            const sidecarText = await sidecarResp.text();
            const sidecar = parseMotionSidecar(JSON.parse(sidecarText), sidecarText);
            clips = applySidecarToClipMeta(clips, sidecar);
          }
        } catch (err) {
          console.warn('[motion] sidecar rejected, keeping the clip manifest:', err);
        }
        clips = clips.concat(await loadMoveLibrary());
        const database = MotionDatabase.parse(featuresJson);
        const engine = new MotionEngine();
        engine.loadClips(clips);
        engine.database = database;
        await attachLearnedMatcher(database);
        return { engine, meta: new Map(clips.map((c) => [c.id, c])), moves: moveClips };
      } catch (err) {
        console.warn('[motion] baked motion assets unavailable, using legacy clips:', err);
        return null;
      }
    })();
  }
  return cached;
}

let moveClips: THREE.AnimationClip[] = [];

/** The extra moves in afl_moves.glb with their timings. Without them the older clips are used. */
async function loadMoveLibrary(): Promise<ClipMeta[]> {
  try {
    const [json, glb] = await Promise.all([
      fetch('./assets/afl_moves.json').then((r) => (r.ok ? r.json() : Promise.reject(new Error(`HTTP ${r.status}`)))),
      new GLTFLoader().loadAsync('./assets/afl_moves.glb'),
    ]);
    const clips = parseClipManifest(json);
    const names = new Set(glb.animations.map((a) => a.name));
    if (clips.some((c) => !names.has(c.id))) throw new Error('afl_moves.json lists a clip the GLB lacks');
    moveClips = glb.animations;
    return clips;
  } catch (err) {
    moveClips = [];
    console.warn('[motion] move library unavailable, keeping the older clips:', err);
    return [];
  }
}

/** #831 learned transition scorer: `?matchmode=database|learned|hybrid`
 * (default database = legacy weighted-metric search). Pure parser so it is
 * unit-testable outside the browser. */
export function parseMatchModeFlag(search: string): MatchMode {
  try {
    const v = new URLSearchParams(search).get('matchmode');
    if (v === 'learned' || v === 'hybrid') return v;
    return 'database';
  } catch {
    return 'database';
  }
}

/** Load the shared learned matcher model (optional). Missing or refused
 * models log a warning and leave the database search in place — the fallback
 * contract, matching the C engines. */
async function attachLearnedMatcher(database: MotionDatabase): Promise<void> {
  const mode = parseMatchModeFlag(
    typeof globalThis !== 'undefined' && globalThis.location ? globalThis.location.search : '',
  );
  if (mode === 'database') return;
  try {
    const res = await fetch('./assets/gait_v1.amlm');
    if (!res.ok) throw new Error(`gait_v1.amlm HTTP ${res.status}`);
    const model = parseLearnedModel(await res.arrayBuffer());
    database.setLearnedMatcher(model, mode);
  } catch (err) {
    console.warn('[motion] learned match model missing/refused; database matching fallback:', err);
  }
}

/** Deterministic per-player gait rate (0.94..1.06) — seed variety until
 * dedicated light/heavy gait clips are authored. */
export function gaitStyle(playerId: number): number {
  const x = Math.sin(playerId * 127.1 + 311.7) * 43758.5453;
  return 0.94 + (x - Math.floor(x)) * 0.12;
}

/**
 * Planted-foot IK is an opt-in experiment (?plantik=1) ported from the Gaelic
 * branch. Off by default until it has had a GPU/visual pass — see
 * docs/MOTION_IK.md. Pure parser so it is unit-testable outside the browser.
 */
export function parsePlantIkFlag(search: string): boolean {
  try {
    return new URLSearchParams(search).get('plantik') === '1';
  } catch {
    return false;
  }
}
/** Speed-driven running legs are on; `?rungait=0` shows the plain clips for comparison. */
export const RUN_GAIT_ENABLED =
  typeof window === 'undefined' || !window.location || new URLSearchParams(window.location.search).get('rungait') !== '0';
/** Clip arms are lined up with the gait once per squad file. */
const phaseOffsets = new WeakMap<object, Map<string, number>>();
export const PLANT_IK_ENABLED =
  typeof window !== 'undefined' ? parsePlantIkFlag(window.location.search) : false;

function wrapAngle(a: number): number {
  while (a > Math.PI) a -= 2 * Math.PI;
  while (a < -Math.PI) a += 2 * Math.PI;
  return a;
}

/** Rotate `bone` in world space so its local +segment axis (fromDir) maps to
 * toDir — three.js equivalent of Gaelic `aimBone` (quatFromTo premultiplied). */
export function aimBoneWorld(
  bone: THREE.Object3D,
  fromDir: THREE.Vector3,
  toDir: THREE.Vector3,
): void {
  const from = fromDir.clone();
  const to = toDir.clone();
  if (from.lengthSq() < 1e-10 || to.lengthSq() < 1e-10) return;
  from.normalize();
  to.normalize();
  const delta = new THREE.Quaternion().setFromUnitVectors(from, to);
  const parentQuat = bone.parent
    ? bone.parent.getWorldQuaternion(new THREE.Quaternion())
    : new THREE.Quaternion();
  const worldQuat = bone.getWorldQuaternion(new THREE.Quaternion());
  const newWorld = delta.multiply(worldQuat);
  bone.quaternion.copy(parentQuat.invert().multiply(newWorld));
}

/**
 * Re-aim a thigh→calf→foot chain so the foot lands on `target` (world space),
 * preserving bone segment lengths. `root` is the common ancestor — its world
 * matrices are refreshed between the four write steps. Exported for tests.
 * Returns false when the solve degenerated (bones left untouched).
 */
export function solveLegChainWorld(
  thigh: THREE.Object3D,
  calf: THREE.Object3D,
  foot: THREE.Object3D,
  target: THREE.Vector3,
  forward: THREE.Vector3,
  root: THREE.Object3D,
): boolean {
  root.updateMatrixWorld(true);
  const hipW = thigh.getWorldPosition(new THREE.Vector3());
  const kneeW = calf.getWorldPosition(new THREE.Vector3());
  const footW = foot.getWorldPosition(new THREE.Vector3());
  const l1 = hipW.distanceTo(kneeW);
  const l2 = kneeW.distanceTo(footW);
  if (l1 < 0.05 || l2 < 0.05) return false;
  const solveKnee = kneeW.clone();
  const solveFoot = footW.clone();
  solveTwoBoneIK(hipW, solveKnee, solveFoot, target.clone(), forward);
  const clampedTarget = solveFoot.clone();
  // 1) rotate the thigh so hip→knee points along hip→solvedKnee
  aimBoneWorld(thigh, kneeW.clone().sub(hipW), solveKnee.clone().sub(hipW));
  root.updateMatrixWorld(true);
  // 2) place the calf joint at the solved knee position
  calf.position.copy(thigh.worldToLocal(solveKnee.clone()));
  root.updateMatrixWorld(true);
  // 3) rotate the calf so knee→foot (post-thigh rotation) points at the target
  const knee2 = calf.getWorldPosition(new THREE.Vector3());
  const foot2 = foot.getWorldPosition(new THREE.Vector3());
  aimBoneWorld(calf, foot2.clone().sub(knee2), clampedTarget.clone().sub(knee2));
  root.updateMatrixWorld(true);
  // 4) place the foot joint at the solved target
  foot.position.copy(calf.worldToLocal(clampedTarget.clone()));
  root.updateMatrixWorld(true);
  return true;
}

const ONE_SHOT_ANIMS: Record<string, string> = {
  kick: 'kick_run',
  handball: 'hand_pass',
  tackle: 'tackle_reach',
  mark_chest: 'chest_mark',
  mark_jump: 'catch',
  mark_speccy: 'speccy',
  pickup: 'pickup',
  celebrate: 'celebrate_jump',
  hit_deck: 'knocked_down',
  missed_tackle: 'stumble',
  tackled_forward: 'tackled_forward',
  tackled_back: 'tackled_back',
};

/** Route the kick one-shot by context: stationary players punt with a set shot,
 * runners use the on-the-run punt. Pure — exported for tests. */
export function routeOneShot(anim: string, speed: number): string {
  if (anim === 'kick') return speed < 0.8 ? 'drop_kick' : 'kick_run';
  return ONE_SHOT_ANIMS[anim] ?? '';
}

export class MotionBinding {
  readonly state = initialMotionState(0);
  private readonly actions = new Map<string, THREE.AnimationAction>();
  private readonly assets: MotionAssets;
  private readonly style: number;
  private prevFacing: number;
  private smoothedTurn = 0;
  private forcedClip: string | null = null;
  private pendingStartPhase: number | null = null;
  private lastSpeed = 0;
  private readonly legs: RunningLegs | null = null;
  private offsets: Map<string, number> = new Map();
  private readonly plants: [PlantSide, PlantSide] = [createPlantSide(), createPlantSide()];
  private bones: {
    thigh: [THREE.Object3D, THREE.Object3D];
    calf: [THREE.Object3D, THREE.Object3D];
    foot: [THREE.Object3D, THREE.Object3D];
  } | null = null;

  constructor(
    mixer: THREE.AnimationMixer,
    gltf: GLTF,
    assets: MotionAssets,
    playerIndex: number,
    facing: number
  ) {
    this.assets = assets;
    this.state = initialMotionState(playerIndex);
    this.state.phase = initialPhase(playerIndex);
    this.style = gaitStyle(playerIndex);
    this.prevFacing = facing;
    const root = mixer.getRoot();
    if (RUN_GAIT_ENABLED && root instanceof THREE.Object3D) {
      const legs = new RunningLegs(root, playerIndex);
      if (legs.ready) {
        this.legs = legs;
        let offsets = phaseOffsets.get(gltf);
        if (!offsets) phaseOffsets.set(gltf, offsets = clipPhaseOffsets(root, gltf.animations));
        this.offsets = offsets;
      }
    }
    for (const clip of [...gltf.animations, ...(assets.moves ?? [])]) {
      const action = mixer.clipAction(clip);
      action.paused = true; // engine owns the clock
      action.clampWhenFinished = true;
      action.setLoop(THREE.LoopRepeat, Infinity);
      action.setEffectiveWeight(0);
      action.enabled = false;
      action.play(); // keep it in the mixer so weight application works
      this.actions.set(clip.name, action);
    }
  }

  /** Force a one-shot (kick, handball, mark_jump, pickup, tackle, ...). Released automatically after follow-through.
   * Kicks route by last-frame speed (set shot when standing, on-the-run punt otherwise).
   * If a pre-release wind-up already advanced a matching clip near contact, preserve it seamlessly. */
  forceOneShot(anim: string): void {
    const curMeta = this.assets.meta.get(this.state.renderClipId);
    const matchesExisting = (() => {
      if (!curMeta) return false;
      if (anim === 'kick') return curMeta.category === 'Kick';
      if (anim === 'handball') return curMeta.category === 'Pass';
      if (anim === 'mark_chest' || anim === 'mark_jump' || anim === 'mark_speccy') return MARK_CLIPS.has(curMeta.id);
      if (anim === 'pickup') return curMeta.id === 'pickup' || curMeta.id === 'mz_aussie_pick_up';
      return false;
    })();
    if (matchesExisting && curMeta) {
      const contactFrac = effectiveContactFraction(curMeta);
      const minPhase = contactFrac > 0 ? Math.max(0.10, contactFrac - 0.22) : 0.15;
      if (this.state.renderPhase >= minPhase) {
        this.forcedClip = curMeta.id;
        this.pendingStartPhase = contactFrac > 0 && this.state.renderPhase < contactFrac - 0.04
          ? Math.max(this.state.renderPhase, contactFrac - 0.03)
          : null;
        return;
      }
    }
    const routed = routeOneShot(anim, this.lastSpeed) || anim;
    const clip = ownedClip(routed, this.actions);
    const resolved = this.actions.has(clip) ? clip : this.actions.has(routed) ? routed : '';
    if (!resolved) return;
    const meta = this.assets.meta.get(resolved);
    if (meta && (!meta.loop || resolved === 'kick_run')) {
      this.forcedClip = resolved;
      const contact = effectiveContactFraction(meta);
      this.pendingStartPhase = contact > 0 ? computeReleasePhase(meta) : null;
    }
  }

  /** Play a move by its clip name from `phase` on, for people who are not players. */
  playMove(clip: string, phase = 0): boolean {
    if (!this.actions.has(clip) || !this.assets.meta.has(clip)) return false;
    this.forcedClip = clip;
    this.pendingStartPhase = Math.max(0, Math.min(0.95, phase));
    return true;
  }

  /** Start a move so that its contact comes in `seconds`: not yet, if there is longer to go than its wind-up. */
  playToContact(clip: string, seconds: number): boolean {
    const meta = this.assets.meta.get(clip);
    if (!meta || meta.contactFraction <= 0) return false;
    const phase = meta.contactFraction - seconds / meta.duration;
    return phase >= 0 && this.playMove(clip, phase);
  }

  /** The move being played, or null once it is over. */
  get move(): string | null {
    return this.forcedClip;
  }

  /** The kick, mark, tackle or fall on show and how far through it he is; null when he is just moving. */
  get shown(): { clip: string; phase: number } | null {
    const meta = this.assets.meta.get(this.state.renderClipId);
    if (!meta || (meta.loop && meta.id !== 'kick_run') || ['Locomotion', 'Idle', 'Cut'].includes(meta.category)) return null;
    return { clip: meta.id, phase: this.state.renderPhase };
  }

  /** Repeat a recorded move, frame by frame; null lets him run on. */
  follow(shown: { clip: string; phase: number } | null): void {
    if (!shown) { this.forcedClip = null; return; }
    if (this.forcedClip !== shown.clip) this.playMove(shown.clip, shown.phase);
    else if (this.state.nextClipId === shown.clip) this.state.nextPhase = shown.phase;
    else if (this.state.currentClipId === shown.clip) this.state.phase = shown.phase;
  }

  /** Foot-plant flags for audio/FX; updated every frame. */
  get footPlantedLeft(): boolean {
    return this.legs && this.legs.weight * this.legs.moving > 0.5 ? this.legs.plantedLeft : this.state.footPlantedLeft;
  }
  get footPlantedRight(): boolean {
    return this.legs && this.legs.weight * this.legs.moving > 0.5 ? this.legs.plantedRight : this.state.footPlantedRight;
  }

  update(
    dt: number,
    p: { vx: number; vz: number; facing: number; y?: number },
    ballState: BallState,
    intent: PlayerIntent,
    secondsUntilContact = -1
  ): void {
    // World → facing-root XZ (+z forward, +x right), same convention as the baker.
    const f = p.facing;
    const s = Math.sin(f);
    const c = Math.cos(f);
    const localVel = { x: p.vx * s - p.vz * c, z: p.vx * c + p.vz * s };
    const rawTurn = wrapAngle(f - this.prevFacing) / Math.max(dt, 1e-4);
    this.prevFacing = f;
    // low-pass the turn rate so single-tick angle noise doesn't thrash the search
    this.smoothedTurn += (rawTurn - this.smoothedTurn) * Math.min(1, dt * 8);

    const speed = Math.hypot(p.vx, p.vz);
    this.lastSpeed = speed;
    let windupClip: string | null = null;
    if (!this.forcedClip && secondsUntilContact > 0.001) {
      if (intent === 'shoot') {
        windupClip = ownedClip(routeOneShot('kick', speed), this.actions);
      } else if (intent === 'pass') {
        windupClip = ownedClip('hand_pass', this.actions);
      } else if (ballState === 'Aerial') {
        const key = intent === 'dive' ? 'speccy' : intent === 'control' ? 'chest_mark' : 'catch';
        windupClip = ownedClip(key, this.actions);
        if (!this.actions.has(windupClip)) windupClip = ownedClip('catch', this.actions);
      } else if (ballState === 'Approaching') {
        windupClip = ownedClip('pickup', this.actions);
      }
      if (windupClip && !this.actions.has(windupClip)) windupClip = null;
    }
    const sprint = speed > 5.4 && ballState === 'None' && (intent === 'move' || intent === 'sprint')
      ? (this.legs ? 'run' : ownedClip('sprint', this.actions)) : null; // the run clip has the better sprinting arms
    const forced = this.forcedClip ?? windupClip ?? (sprint && this.actions.has(sprint) ? sprint : null);
    const startPhase = this.pendingStartPhase;
    this.pendingStartPhase = null;
    this.assets.engine.update(
      this.state, speed, -this.smoothedTurn, ballState, intent, dt,
      secondsUntilContact, 1, null, localVel, localVel, forced, this.style, startPhase
    );
    // release the forced one-shot once its follow-through finishes cleanly
    if (this.forcedClip) {
      const meta = this.assets.meta.get(this.state.currentClipId);
      if (!this.state.nextClipId && meta) {
        const contact = effectiveContactFraction(meta);
        const donePhase = meta.loop
          ? (contact > 0 ? Math.min(0.90, contact + 0.30) : 0.88)
          : (contact > 0 && meta.category !== 'Tackle' ? Math.min(0.96, contact + 0.30) : 0.97);
        if (this.state.phase >= donePhase) {
          this.forcedClip = null;
        }
      }
    }

    this.legs?.advance(dt, { vx: localVel.x, vz: localVel.z, share: this.gaitShare(p.y ?? 0) });
    this.applyPose();
    this.legs?.restore();
  }

  /** How much of the legs the running gait owns. A jump, a strike, a scoop or a fall has its own
   * legs; a handball is done on the run, and a kicker runs on after his follow-through. */
  private gaitShare(height: number): number {
    if (height > 0.03) return 0;
    const meta = this.assets.meta.get(this.state.renderClipId);
    if (!meta) return 0;
    if (meta.id === CHEST_MARK_CLIP) return 1;
    if (meta.id === 'kick_run' || meta.category === 'Kick' || meta.category === 'Approach') {
      const contact = effectiveContactFraction(meta);
      return contact > 0 && (this.state.renderPhase - contact) * meta.duration > 0.26 ? 1 : 0;
    }
    return meta.category === 'Locomotion' || meta.category === 'Idle' || meta.category === 'Pass'
      || meta.category === 'Cut' ? 1 : 0;
  }

  /** Draw the running legs over the clip. Call after `mixer.update(dt)` and with the root in place. */
  drawLegs(dt = 0): void {
    this.legs?.apply();
    this.legs?.hold('l', this.kickPlanted(), dt);
  }

  /** A right-foot kick stands on the left foot from just before the strike until just after it. */
  private kickPlanted(): boolean {
    const meta = this.assets.meta.get(this.state.renderClipId);
    if (!meta || meta.category !== 'Kick' || this.lastSpeed < 0.8) return false;
    const contact = effectiveContactFraction(meta);
    const since = (this.state.renderPhase - contact) * meta.duration;
    return contact > 0 && since > -0.13 && since < 0.1;
  }

  /**
   * Planted-foot IK (Gaelic `plantFeet`/`plantOne` port, flag-gated).
   * Call AFTER `mixer.update(dt)` and after the root's position/rotation are
   * set for this frame. Re-solves the leg so a stance foot stays anchored to
   * the ground point where it landed while the clip blends or the body
   * translates over it. Authored foot orientation is kept; only the leg chain
   * is re-aimed. No-op unless ?plantik=1.
   */
  plantIk(dt: number, root: THREE.Object3D, forwardX: number, forwardZ: number): void {
    if (!PLANT_IK_ENABLED) return;
    if (!this.bones) {
      const find = (name: string) => root.getObjectByName(name) ?? null;
      const thighL = find('thigh_l'); const thighR = find('thigh_r');
      const calfL = find('calf_l'); const calfR = find('calf_r');
      const footL = find('foot_l'); const footR = find('foot_r');
      if (!thighL || !thighR || !calfL || !calfR || !footL || !footR) return;
      this.bones = { thigh: [thighL, thighR], calf: [calfL, calfR], foot: [footL, footR] };
    }
    const legs = this.bones;
    // One-shot leg actions (kick/tackle/…) keep the authored foot — Gaelic `legBusy`.
    if (this.forcedClip || this.lastSpeed < 0.45) {
      for (const side of this.plants) { side.on = false; side.weight = 0; }
      return;
    }
    root.updateMatrixWorld(true);
    const forward = new THREE.Vector3(forwardX, 0, forwardZ);
    if (forward.lengthSq() < 1e-8) forward.set(0, 0, 1);
    forward.normalize();
    const groundY = 0.08; // foot rest height, matches Gaelic `rel.y = 0.08`
    for (let i = 0; i < 2; i++) {
      const side = this.plants[i];
      const thigh = legs.thigh[i]; const calf = legs.calf[i]; const foot = legs.foot[i];
      const hipW = thigh.getWorldPosition(new THREE.Vector3());
      const kneeW = calf.getWorldPosition(new THREE.Vector3());
      const footW = foot.getWorldPosition(new THREE.Vector3());
      updatePlantSide(side, dt, footW.y, footW);
      if (side.weight <= 0.001) continue; // nothing planted this side
      const l1 = hipW.distanceTo(kneeW);
      const l2 = kneeW.distanceTo(footW);
      if (l1 < 0.05 || l2 < 0.05) { side.on = false; side.weight = 0; continue; }
      // World anchor of the stance foot, blended in by the plant weight.
      const anchor = new THREE.Vector3(side.x, groundY, side.z);
      if (hipW.distanceTo(anchor) > (l1 + l2) * MAX_REACH_FACTOR) {
        // Out of reach: release the plant (this is the push-off).
        side.on = false;
        side.weight = 0; // spring back to the authored pose next frame
        continue;
      }
      const target = footW.clone().lerp(anchor, side.weight);
      { // #1045: cap excursion at 45deg from vertical so plant-IK cannot rotate
        // the leg toward a split when the anchor lies far ahead/behind the hip.
        const maxHoriz = Math.max(hipW.y - groundY, 0.05);
        const offX = target.x - hipW.x, offZ = target.z - hipW.z;
        const horiz = Math.hypot(offX, offZ);
        if (horiz > maxHoriz && horiz > 1e-4) {
          const k = maxHoriz / horiz;
          target.x = hipW.x + offX * k;
          target.z = hipW.z + offZ * k;
        }
      }
      solveLegChainWorld(thigh, calf, foot, target, forward, root);
    }
  }

  private applyPose(): void {
    const st = this.state;
    const cur = st.currentClipId;
    const nxt = st.nextClipId;
    for (const [name, action] of this.actions) {
      let weight = 0;
      if (name === cur && cur.length > 0) weight = nxt.length > 0 ? 1 - st.blendWeight : 1;
      else if (name === nxt && nxt.length > 0) weight = st.blendWeight;
      action.enabled = weight > 0.001;
      action.setEffectiveWeight(weight);
    }
    const setTime = (name: string, phase: number) => {
      if (!name) return;
      const action = this.actions.get(name);
      const meta = this.assets.meta.get(name);
      if (!action || !meta) return;
      const offset = this.legs && this.legs.weight > 0 && this.legs.moving > 0.02 ? this.offsets.get(name) : undefined;
      const at = offset === undefined ? phase : wrapPhase(this.legs!.phase + offset);
      action.time = Math.min(Math.max(at, 0), 1) * meta.duration;
    };
    setTime(cur, st.phase);
    setTime(nxt, st.nextPhase);
  }
}
