import { RUCK_CLIP, ownedClip } from '../motion/ownedClips';
import { MODEL_FORWARD, playerModelYaw } from '../sim/locomotion';
import { followFlight } from '../sim/ball';
import { CATCH_RADIUS, CHEST_MARK_Y, OVERHEAD_REACH_Y, SPOIL_RADIUS } from '../sim/match';
import { fallsBackwards } from '../sim/tackleFall';
import { inHuddle } from '../sim/celebration';
import { lineAt } from '../rules/field';
/**
 * Players — the rigged, skinned, animated footballers in `assets/afl_player.glb`
 * (five detailed Sprite Forge players, see tools/build_sforge_players.py; the
 * older `gaelic_player.glb` squad is the fallback). Club colours are applied at
 * runtime: home sides wear dark shorts and away sides light ones, as in the AFL.
 */
import * as THREE from 'three';
import { GLTF } from 'three/addons/loaders/GLTFLoader.js';
import { clone as skeletonClone } from 'three/addons/utils/SkeletonUtils.js';
import { MatchState, PlayerState, TeamId, slotOf } from '../rules/types';
import { MotionBinding, type MotionAssets } from './motionBinding';
import { basePartName, collectLodKits, lodDistance, pickLodLevel, setLodLevel, LOD_DISTANCES, type LodKit, type LodLevel } from './lod';
import { ensureJerseyUvs } from './jerseyUvs';
import { guernseyAtlasTexture, guernseyTexture } from './guernsey';
import {
  AUSSIE_BALL_CONTACT_RADIUS,
  AUSSIE_GRIP_CLEARANCE,
  AUSSIE_PALM_DEPTH,
  gripContactClampCurl,
  gripContactPlaceBall,
} from './gripContact';
import { HoldBall } from './holdBall';

export interface PlayerView {
  root: THREE.Group;
  mixer: THREE.AnimationMixer;
  actions: Map<string, THREE.AnimationAction>;
  current: string;
  playerId: number;
  team: TeamId;
  number: number;
  facing: number;
  /** Coloured ground ring (yellow + pulsing for the controlled player). */
  ring: THREE.Mesh<THREE.RingGeometry, THREE.MeshBasicMaterial>;
  /** Pass-assist ring: cyan = handpass target, orange = kick target, hidden otherwise. */
  targetRing: THREE.Mesh<THREE.RingGeometry, THREE.MeshBasicMaterial>;
  /** White ring that shrinks and fades for ~0.7 s after control switches. */
  flashRing: THREE.Mesh<THREE.RingGeometry, THREE.MeshBasicMaterial>;
  /** Always-on overhead marker for the controlled player — visible in a scrum. */
  chevron: THREE.Mesh<THREE.ConeGeometry, THREE.MeshBasicMaterial>;
  /** Ground-hugging blob shadow (fades with jump height; counter-set in sync). */
  shadow: THREE.Mesh<THREE.CircleGeometry, THREE.MeshBasicMaterial>;
  /** Arena Motion Engine binding — null when baked assets failed to load (legacy path). */
  motion: MotionBinding | null;
  /** Hands on the ball while he carries it. */
  hold: HoldBall;
  /** LOD kits for this clone — empty with the shipped asset (no _lodN nodes). */
  lodKits: LodKit[];
  /** How many of his missed tackles have been shown. */
  missedTackles: number;
  fends: number;
  leaps: number;
  /** Moves he has made in the celebration under way. */
  celebrated: number;
  /** Cached level so visibility is only flipped on change (-1 = force apply). */
  lodLevel: LodLevel | -1;
}

export interface Teams {
  home: { primary: string; secondary: string; name: string; pattern?: import('./guernsey').GuernseyPattern };
  away: { primary: string; secondary: string; name: string; pattern?: import('./guernsey').GuernseyPattern };
}

export type PlayerAnim =
  | 'idle' | 'walk' | 'run' | 'sprint' | 'run_ball' | 'kick' | 'handball'
  | 'tackle' | 'mark_chest' | 'mark_jump' | 'mark_speccy' | 'pickup' | 'celebrate' | 'hit_deck' | 'tackled_forward' | 'tackled_back' | 'missed_tackle';

/** Appearances a squad file carries: `v0_`, `v1_`... taken from its node names. */
export function variantPrefixes(scene: THREE.Object3D): string[] {
  const found = new Set<string>();
  scene.traverse((o) => {
    // Only drawn parts count: a leftover helper node on its own would be an invisible player.
    const m = (o as THREE.Mesh).isMesh ? /^v\d+_/.exec(o.name ?? '') : null;
    if (m) found.add(m[0]);
  });
  return [...found].sort((a, b) => parseInt(a.slice(1), 10) - parseInt(b.slice(1), 10));
}

/**
 * Bodies are drawn a little larger than life. An Australian rules ground is more than twice the size of a
 * soccer pitch, so the camera has to stand further off; this gives back some of what that costs. The ball,
 * the ground and every distance in the match stay as they are.
 */
export const BODY_SCALE = 1.15;

/** Small, fixed height differences, so players who share a face do not look like copies. */
export function playerStature(id: number): number {
  return 0.975 + 0.055 * (((id * 7) % 11) / 10);
}

/** Game-facing anim name → Gaelic_Football_3d clip. */
const CLIP_ALIASES: Record<string, string> = {
  idle: 'idle',
  walk: 'jog',
  run: 'run',
  sprint: 'run',
  run_ball: 'run_ball',
  kick: 'kick_run',
  handball: 'hand_pass',
  tackle: 'tackle_reach',
  mark_chest: 'catch',
  mark_jump: 'catch',
  mark_speccy: 'catch',
  pickup: 'pickup',
  celebrate: 'celebrate_jump',
  hit_deck: 'knocked_down',
  missed_tackle: 'stumble',
  tackled_forward: 'knocked_down',
  tackled_back: 'knocked_down',
};

/** Per-anim default playback rate (sprint plays the run clip faster). */
const ANIM_TIMESCALE: Record<string, number> = {
  sprint: 1.18,
  walk: 0.9,
};

let shadowTex: THREE.CanvasTexture | null = null;

/** Soft radial blob used for contact shadows (one texture, shared by everyone). */
function getShadowTexture(): THREE.CanvasTexture {
  if (shadowTex) return shadowTex;
  const c = document.createElement('canvas');
  c.width = 128;
  c.height = 128;
  const g = c.getContext('2d')!;
  const grad = g.createRadialGradient(64, 64, 6, 64, 64, 64);
  grad.addColorStop(0, 'rgba(0,0,0,0.55)');
  grad.addColorStop(0.62, 'rgba(0,0,0,0.28)');
  grad.addColorStop(1, 'rgba(0,0,0,0)');
  g.fillStyle = grad;
  g.fillRect(0, 0, 128, 128);
  shadowTex = new THREE.CanvasTexture(c);
  return shadowTex;
}

function upgradeToPhysical(m: THREE.MeshStandardMaterial): THREE.MeshPhysicalMaterial {
  if (m instanceof THREE.MeshPhysicalMaterial) return m.clone();
  return new THREE.MeshPhysicalMaterial({
    name: m.name,
    color: m.color.clone(),
    map: m.map,
    normalMap: m.normalMap,
    normalScale: m.normalScale.clone(),
    roughnessMap: m.roughnessMap,
    metalnessMap: m.metalnessMap,
    aoMap: m.aoMap,
    aoMapIntensity: m.aoMapIntensity,
    roughness: m.roughness,
    metalness: m.metalness,
    alphaMap: m.alphaMap,
    alphaTest: m.alphaTest,
    transparent: m.transparent,
    opacity: m.opacity,
    side: m.side,
    vertexColors: m.vertexColors,
  });
}

function tintKits(root: THREE.Object3D, team: TeamId, teams: Teams, number: number): void {
  const kit = team === 0 ? teams.home : teams.away;
  root.traverse((obj) => {
    if (!(obj instanceof THREE.Mesh)) return;
    const wasSingle = !Array.isArray(obj.material);
    const mats = (Array.isArray(obj.material) ? obj.material : [obj.material]) as THREE.MeshStandardMaterial[];
    const meshName = basePartName((obj.name ?? '').toLowerCase());
    const cloned = mats.map((m) => {
      const mName = (m.name ?? '').toLowerCase();
      const isLegacyKit = mName === 'kit';
      const hasPbrMaps = Boolean(m.normalMap || m.roughnessMap || !isLegacyKit);

      if (meshName.endsWith('jersey')) {
        if (isLegacyKit) {
          const mat = m.clone();
          ensureJerseyUvs((obj as THREE.Mesh).geometry as THREE.BufferGeometry);
          mat.map = guernseyTexture({
            primary: kit.primary, secondary: kit.secondary,
            pattern: kit.pattern ?? 'solid', number: number > 0 ? number : null,
          });
          mat.color = new THREE.Color(0xffffff);
          mat.roughness = 0.82;
          mat.metalness = 0.02;
          return mat;
        }
        const mat = upgradeToPhysical(m);
        mat.map = guernseyAtlasTexture({
          primary: kit.primary, secondary: kit.secondary,
          pattern: kit.pattern ?? 'solid', number: number > 0 ? number : null,
        });
        mat.color = new THREE.Color(0xffffff);
        mat.roughness = 1.0;
        mat.metalness = 0.0;
        mat.sheen = 0.28;
        mat.sheenRoughness = 0.72;
        mat.sheenColor = new THREE.Color(kit.secondary);
        return mat;
      }

      if (meshName.endsWith('shorts') || meshName.endsWith('socks')) {
        if (isLegacyKit) {
          const mat = m.clone();
          mat.color = new THREE.Color(kit.secondary);
          mat.roughness = 0.82;
          mat.metalness = 0.02;
          return mat;
        }
        const mat = upgradeToPhysical(m);
        mat.color = new THREE.Color(meshName.endsWith('socks') || team === 0 ? kit.primary : kit.secondary);
        mat.roughness = 1.0;
        mat.metalness = 0.0;
        mat.sheen = 0.22;
        mat.sheenRoughness = 0.76;
        mat.sheenColor = new THREE.Color(kit.secondary);
        return mat;
      }

      if (meshName.endsWith('boots')) {
        if (isLegacyKit || !m.map) {
          const mat = m.clone();
          mat.color = new THREE.Color(0x151515);
          mat.roughness = 0.55;
          mat.metalness = 0.05;
          return mat;
        }
        const mat = upgradeToPhysical(m);
        mat.color = new THREE.Color(0xffffff);
        mat.roughness = 1.0;
        return mat;
      }

      if (hasPbrMaps && mName.startsWith('skin_')) {
        const mat = upgradeToPhysical(m);
        mat.roughness = 1.0;
        mat.metalness = 0.0;
        mat.sheen = 0.30;
        mat.sheenRoughness = 0.66;
        mat.sheenColor = new THREE.Color(0xff9270);
        return mat;
      }

      if (mName.startsWith('eyes_')) {
        const mat = upgradeToPhysical(m);
        mat.roughness = 0.16;
        mat.metalness = 0.0;
        mat.clearcoat = 1.0;
        mat.clearcoatRoughness = 0.05;
        return mat;
      }

      if (mName.startsWith('hair_cards_')) {
        const mat = m.clone();
        mat.alphaTest = 0.44;
        mat.alphaToCoverage = true;
        mat.side = THREE.DoubleSide;
        mat.roughness = 0.78;
        mat.metalness = 0.0;
        return mat;
      }

      return m.clone();
    });
    // Keep the original shape: three.js only iterates geometry.groups when the
    // material is an array, and these geometries have no groups — an array
    // here would render NOTHING at all.
    obj.material = wasSingle ? cloned[0] : cloned;
    obj.castShadow = true;
    obj.receiveShadow = false;
    if (obj instanceof THREE.SkinnedMesh) {
      obj.frustumCulled = false;
    }
  });
}

export function createPlayerViews(
  gltf: GLTF,
  state: MatchState,
  teams: Teams,
  motionAssets: MotionAssets | null = null
): Map<number, PlayerView> {
  const views = new Map<number, PlayerView>();
  const clips = new Map<string, THREE.AnimationClip>();
  for (const clip of gltf.animations) clips.set(clip.name, clip);

  // Pre-build one pruned template per appearance variant so per-player clones
  // don't carry the other variants' meshes around.
  const templates = variantPrefixes(gltf.scene).map((prefix) => {
    const t = skeletonClone(gltf.scene) as THREE.Group;
    const drop: THREE.Object3D[] = [];
    t.traverse((o) => {
      const m = /^v\d+_/.exec(o.name ?? '');
      if (m && !o.name.startsWith(prefix)) drop.push(o);
    });
    for (const o of drop) o.removeFromParent();
    return t;
  });

  for (const p of state.players) {
    const template = templates[(p.id + p.team * 2) % templates.length];
    const root = skeletonClone(template) as THREE.Group;
    const lodKits = collectLodKits(root);
    if (lodKits.length) setLodLevel(lodKits, 0);
    tintKits(root, p.team, teams, p.number);
    root.scale.setScalar(BODY_SCALE * playerStature(p.id)); // the running legs read this, so feet still hold
    root.position.set(p.x, 0, p.z);
    root.rotation.y = playerModelYaw(p.facing);

    const mixer = new THREE.AnimationMixer(root);
    const actions = new Map<string, THREE.AnimationAction>();
    for (const [gameName, clipName] of Object.entries(CLIP_ALIASES)) {
      const clip = clips.get(ownedClip(gameName === 'sprint' ? 'sprint' : clipName, clips)) ?? clips.get(clipName);
      if (!clip) continue;
      const action = mixer.clipAction(clip);
      if (gameName === 'kick' || gameName === 'handball' || gameName === 'tackle' || gameName === 'mark_jump' || gameName === 'hit_deck' || gameName === 'tackled_forward' || gameName === 'tackled_back' || gameName === 'missed_tackle') {
        action.setLoop(THREE.LoopOnce, 1);
        action.clampWhenFinished = true;
      }
      actions.set(gameName, action);
    }
    const idle = actions.get('idle');
    idle?.play();
    const hold = new HoldBall(root);
    const motion = motionAssets
      ? new MotionBinding(mixer, gltf, motionAssets, p.id, p.facing)
      : null;

    // ground ring: light-blue (home) / pink (away), yellow + pulse when controlled
    const ring = new THREE.Mesh(
      new THREE.RingGeometry(1.18, 1.46, 28),
      new THREE.MeshBasicMaterial({
        color: p.team === 0 ? 0x7fd0ff : 0xff8f8f,
        transparent: true,
        opacity: 0.65,
        side: THREE.DoubleSide,
        depthWrite: false,
      })
    );
    ring.rotation.x = -Math.PI / 2;
    ring.position.y = 0.03;
    ring.renderOrder = 2;
    root.add(ring);

    const targetRing = new THREE.Mesh(
      new THREE.RingGeometry(1.52, 1.8, 28),
      new THREE.MeshBasicMaterial({
        color: 0x35e0ff,
        transparent: true,
        opacity: 0.9,
        side: THREE.DoubleSide,
        depthWrite: false,
      })
    );
    targetRing.rotation.x = -Math.PI / 2;
    targetRing.position.y = 0.038;
    targetRing.renderOrder = 3;
    targetRing.visible = false;
    root.add(targetRing);

    const flashRing = new THREE.Mesh(
      new THREE.RingGeometry(1.12, 1.24, 28),
      new THREE.MeshBasicMaterial({
        color: 0xffffff,
        transparent: true,
        opacity: 0,
        side: THREE.DoubleSide,
        depthWrite: false,
      })
    );
    flashRing.rotation.x = -Math.PI / 2;
    flashRing.position.y = 0.045;
    flashRing.renderOrder = 4;
    flashRing.visible = false;
    root.add(flashRing);

    const chevron = new THREE.Mesh(
      new THREE.ConeGeometry(0.34, 0.66, 4),
      new THREE.MeshBasicMaterial({
        color: 0xffd23f,
        transparent: true,
        opacity: 0.95,
        depthTest: false,
      })
    );
    chevron.rotation.x = Math.PI; // apex down
    chevron.position.y = 2.42;
    chevron.renderOrder = 10;
    chevron.visible = false;
    root.add(chevron);

    // blob contact shadow — cheap, grounds the player at broadcast distance
    const shadow = new THREE.Mesh(
      new THREE.CircleGeometry(0.62, 20),
      new THREE.MeshBasicMaterial({
        map: getShadowTexture(),
        transparent: true,
        opacity: 0.42,
        depthWrite: false,
      })
    );
    shadow.rotation.x = -Math.PI / 2;
    shadow.position.y = 0.02;
    shadow.renderOrder = 1;
    root.add(shadow);

    views.set(p.id, {
      root,
      mixer,
      actions,
      current: 'idle',
      playerId: p.id,
      team: p.team,
      number: p.number,
      facing: p.facing,
      ring,
      targetRing,
      flashRing,
      chevron,
      shadow,
      motion,
      hold,
      lodKits,
      missedTackles: p.missedTackles ?? 0,
      fends: p.fends ?? 0,
      leaps: p.leaps ?? 0,
      celebrated: 0,
      lodLevel: 0,
    });
  }
  return views;
}

/** Smoothly switch the playing clip (with a cross-fade). */
export function playAnim(view: PlayerView, anim: PlayerAnim, fade = 0.18): void {
  if (view.current === anim) return;
  const next = view.actions.get(anim);
  const prev = view.actions.get(view.current);
  if (!next) return;
  next.enabled = true;
  next.reset();
  next.setEffectiveTimeScale(ANIM_TIMESCALE[anim] ?? 1);
  next.setEffectiveWeight(1);
  next.play();
  if (prev && prev !== next) prev.crossFadeTo(next, fade, false);
  view.current = anim;
}

/** How far the ball has dropped from his hands to his boot, 0 to 0.72, while a kick is on its way. */
export function kickDrop(windup: PlayerState['disposalWindup'], heldCharge: number): number {
  const drawn = Math.min(1, Math.max(0, windup?.asked?.charge ?? heldCharge)) * 0.65;
  if (windup?.kind !== 'kick') return windup ? 0 : drawn;
  const swung = Math.min(1, Math.max(0, 1 - windup.remaining / Math.max(0.05, windup.duration)));
  return drawn + (0.72 - drawn) * swung;
}

/** Gait / disposal intent + contact countdown for the motion engine (#675 / #692). */
export function pickDisposalTiming(
  p: PlayerState,
  ball: { holderId: number | null },
  celebrating: boolean,
  humanKickCharge = 0,
): { intent: import('../motion').PlayerIntent; secondsUntilContact: number } {
  if (celebrating) return { intent: 'celebrate', secondsUntilContact: -1 };
  if (p.disposalWindup && ball.holderId === p.id && p.disposalWindup.remaining > 0) {
    return {
      intent: p.disposalWindup.kind === 'kick' ? 'shoot' : 'pass',
      secondsUntilContact: Math.max(0.01, p.disposalWindup.remaining),
    };
  }
  if (humanKickCharge > 0 && ball.holderId === p.id) {
    const t = Math.min(1, Math.max(0, humanKickCharge));
    return {
      intent: 'shoot',
      secondsUntilContact: Math.max(0.06, 0.28 * (1 - t * 0.72)),
    };
  }
  const speed = Math.hypot(p.vx, p.vz);
  return { intent: speed > 6.2 ? 'sprint' : 'move', secondsUntilContact: -1 };
}

/** How a ball at this height is marked: on the chest without breaking stride, overhead, or with a leap. */
export function markStyle(ballHeight: number): 'mark_chest' | 'mark_jump' | 'mark_speccy' {
  if (ballHeight > 2.2) return 'mark_speccy';
  return ballHeight > 1.6 ? 'mark_jump' : 'mark_chest';
}
/** He starts going up for a mark this long before the ball gets there, seconds. */
const MARK_WINDUP_S = 0.45;
const MARK_INTENT = { mark_chest: 'control', mark_jump: 'trap', mark_speccy: 'dive' } as const;

/** Pre-contact approach timing for airborne marks and ground scoops (#675 / #692). */
export function pickApproachTiming(
  p: PlayerState,
  state: Pick<MatchState, 'ball' | 'players'>,
): { ballState: import('../motion/clipMeta').BallState; intent: import('../motion').PlayerIntent; secondsUntilContact: number } | null {
  const b = state.ball;
  if (b.mode !== 'loose' || p.onBench) return null;
  const dist = Math.hypot(b.x - p.x, b.z - p.z);
  // Only a ball on its way to him: a kicker does not reach for the ball he has just kicked.
  if (dist > 0.6 && (p.x - b.x) * (b.vx - p.vx) + (p.z - b.z) * (b.vz - p.vz) <= 0) return null;
  const aerialCandidate = b.y >= 1.25 && b.y <= 3.8 && b.vy <= 6.5 && dist <= 3.2;
  const groundCandidate = b.y < 1.15 && dist <= 2.4 && Math.hypot(b.vx, b.vz) < 12;
  if (!aerialCandidate && !groundCandidate) return null;

  let minDist = dist;
  for (const other of state.players) {
    if (other.onBench || other.id === p.id) continue;
    const d = Math.hypot(b.x - other.x, b.z - other.z);
    if (d < minDist) minDist = d;
  }
  if (dist > minDist + 0.45) return null;

  const closing = Math.max(aerialCandidate ? 3.5 : 3.0, Math.hypot(p.vx - b.vx, p.vz - b.vz));
  const eta = dist / closing;
  if (aerialCandidate && eta <= MARK_WINDUP_S) {
    return {
      ballState: 'Aerial',
      intent: MARK_INTENT[markStyle(b.y)],
      secondsUntilContact: Math.max(0.05, eta),
    };
  }
  if (groundCandidate && eta <= 0.35) {
    return {
      ballState: 'Approaching',
      intent: 'none',
      secondsUntilContact: Math.max(0.05, eta),
    };
  }
  return null;
}

export const SPOIL_CLIP = 'afl_spoil';
export const FEND_CLIP = 'afl_fend_off';
/** How far ahead a kick is followed to see who will meet it, seconds. */
const SPOIL_LOOK_AHEAD = 0.8;

/**
 * The defender who will be there to spoil a kick, how soon he meets it and how high it will be. He is the
 * nearest opponent of the first man who can mark it. Whether he gets it is the match's business.
 */
export function pickSpoiler(state: MatchState): { id: number; manId: number; eta: number; height: number } | null {
  const b = state.ball;
  if (state.phase !== 'live' || b.mode !== 'loose' || b.lastDisposal !== 'kick' || b.bounced || b.touched) return null;
  const on = state.players.filter((p) => !p.onBench && !p.down && p.id !== b.kickedById
    && Math.hypot(p.x - b.x, p.z - b.z) < SPOIL_LOOK_AHEAD * 26 + 4);
  let found: { id: number; manId: number; eta: number; height: number } | null = null;
  followFlight(b, SPOIL_LOOK_AHEAD, ({ x, y, z }, t) => {
    if (y < CHEST_MARK_Y) return t > 0.2;
    if (y > OVERHEAD_REACH_Y) return false;
    const off = (p: PlayerState, px: number, pz: number) => Math.hypot(p.x + p.vx * t - px, p.z + p.vz * t - pz);
    let man: PlayerState | null = null;
    for (const p of on) if (off(p, x, z) < CATCH_RADIUS && (!man || off(p, x, z) < off(man, x, z))) man = p;
    if (!man) return false;
    const { id: manId, team, x: mx, z: mz, vx, vz } = man;
    const reach = (p: PlayerState) => Math.min(off(p, x, z), off(p, mx + vx * t, mz + vz * t));
    const spoiler = on.filter((p) => p.team !== team && reach(p) < SPOIL_RADIUS).sort((c, d) => reach(c) - reach(d))[0];
    if (spoiler) found = { id: spoiler.id, manId, eta: t, height: y };
    return true;
  });
  return found;
}

const GRIP_FINGERS = ['index', 'middle', 'ring', 'pinky', 'thumb'] as const;
const GRIP_SIDES = ['l', 'r'] as const;

function pushWorld(obj: THREE.Object3D, joints: number[]): void {
  const v = obj.getWorldPosition(_gripTmp);
  joints.push(v.x, v.y, v.z);
}

const _gripTmp = new THREE.Vector3();
const _gripForward = new THREE.Vector3();

/** Seat a held ball on the palm and open any finger that would pass through it. */
function seatCarryBall(view: PlayerView, hand: THREE.Object3D): { x: number; y: number; z: number } {
  const other = view.root.getObjectByName('hand_l');
  const joints: number[] = [];
  const bones: THREE.Object3D[] = [];
  for (const side of GRIP_SIDES) {
    for (const finger of GRIP_FINGERS) {
      const chain = [1, 2, 3].map((k) => view.root.getObjectByName(`${finger}_0${k}_${side}`));
      if (chain.some((b) => !b)) continue;
      for (const bone of chain) {
        pushWorld(bone!, joints);
        bones.push(bone!);
      }
    }
  }
  // Between his hands once he has both on it; until then in the one that has it.
  const palm = hand.getWorldPosition(new THREE.Vector3());
  if (other) {
    const left = other.getWorldPosition(new THREE.Vector3());
    const middle = palm.clone().add(left).multiplyScalar(0.5);
    if (view.hold.oneHand === 'l') palm.copy(left);
    palm.lerp(middle, view.hold.weight);
  }
  _gripForward.set(0, 0, 1).applyQuaternion(view.root.quaternion);
  const ball = [palm.x, palm.y, palm.z];
  const nFingers = bones.length / 3;
  const clearance = AUSSIE_GRIP_CLEARANCE + AUSSIE_PALM_DEPTH;
  gripContactPlaceBall(
    ball,
    AUSSIE_BALL_CONTACT_RADIUS,
    clearance,
    [palm.x, palm.y, palm.z],
    [_gripForward.x, _gripForward.y, _gripForward.z],
    nFingers > 0 ? joints : null,
    nFingers * 3,
    false,
  );
  if (nFingers > 0) gripContactClampCurl(ball, AUSSIE_BALL_CONTACT_RADIUS, clearance, joints, nFingers);
  for (let i = 0; i < bones.length; i++) {
    const parent = bones[i].parent;
    if (!parent) continue;
    parent.updateWorldMatrix(true, false);
    _gripTmp.set(joints[i * 3], joints[i * 3 + 1], joints[i * 3 + 2]);
    bones[i].position.copy(parent.worldToLocal(_gripTmp));
    bones[i].updateWorldMatrix(true, false);
  }
  return { x: ball[0], y: ball[1], z: ball[2] };
}

/** How far in front of him the ball comes down to be kicked, metres. */
const BALL_DROP_AHEAD = 0.42;

/** Sample rendered contact bone (`hand_r` / `foot_r`, with optional drop blend) in world space. */
export function getPlayerContactBoneWorldPos(
  view: PlayerView | undefined,
  kind: 'carry' | 'handball' | 'kick',
  kickDropBlend = 0,
): { x: number; y: number; z: number } | null {
  if (!view) return null;
  view.root.updateMatrixWorld(true);
  const hand = view.root.getObjectByName('hand_r');
  const foot = view.root.getObjectByName('foot_r');
  if (kind === 'kick') {
    if (foot && kickDropBlend >= 0.999) {
      const wp = foot.getWorldPosition(new THREE.Vector3());
      return { x: wp.x, y: wp.y + 0.10, z: wp.z };
    }
    if (hand && foot && kickDropBlend > 0) {
      const h = hand.getWorldPosition(new THREE.Vector3());
      const f = foot.getWorldPosition(new THREE.Vector3());
      f.y += 0.10;
      h.lerp(f, Math.min(1, Math.max(0, kickDropBlend)));
      // He drops it in front of him: it does not follow hand or boot while they are drawn back.
      const body = view.root.getWorldPosition(new THREE.Vector3());
      const forward = new THREE.Vector3(...MODEL_FORWARD).applyQuaternion(view.root.getWorldQuaternion(new THREE.Quaternion()));
      const behind = BALL_DROP_AHEAD - ((h.x - body.x) * forward.x + (h.z - body.z) * forward.z);
      if (behind > 0) h.addScaledVector(forward, behind * Math.min(1, kickDropBlend * 3));
      return { x: h.x, y: h.y, z: h.z };
    }
    if (foot) {
      const wp = foot.getWorldPosition(new THREE.Vector3());
      return { x: wp.x, y: wp.y + 0.10, z: wp.z };
    }
  }
  if (hand && kind === 'carry') return seatCarryBall(view, hand);
  if (hand) {
    const wp = hand.getWorldPosition(new THREE.Vector3());
    return { x: wp.x, y: wp.y, z: wp.z };
  }
  return null;
}

/** Gait intent for the motion engine (one-shot actions force their clip instead). */
function pickIntent(
  p: PlayerState,
  ball: { holderId: number | null },
  celebrating: boolean,
  controlled: boolean,
): import('../motion').PlayerIntent {
  void controlled;
  return pickDisposalTiming(p, ball, celebrating).intent;
}

/** Ball context for clip matching. Loose balls read as 'None': the Approach rows are
 * one-shot pickup wind-ups, not a gait, and must only fire from explicit events. */
function pickBallState(p: PlayerState, ball: { holderId: number | null }): import('../motion/clipMeta').BallState {
  return ball.holderId === p.id ? 'Possessed' : 'None';
}

/** Decide which clip a player should be showing right now. */
export function chooseAnim(
  p: PlayerState,
  view: PlayerView,
  ball: { mode: string; holderId: number | null },
  isControlled: boolean,
  celebrating: boolean
): PlayerAnim {
  if (celebrating && ball.holderId === p.id) return 'celebrate';
  const speed = Math.hypot(p.vx, p.vz);
  if (ball.holderId === p.id) {
    if (speed > 5.4) return 'run_ball';
    if (speed > 1.2) return 'run_ball';
    return 'idle';
  }
  void view;
  void isControlled;
  if (speed > 6.2) return 'sprint';
  if (speed > 3.2) return 'run';
  if (speed > 0.8) return 'walk';
  return 'idle';
}

const KICKER_CLIPS = ['afl_goal_roar', 'afl_goal_embrace', 'afl_goal_fist'];
const MATE_CLIPS = ['afl_goal_embrace', 'afl_goal_high_five', 'mz_aussie_celebrate', 'afl_goal_fist'];

/** The move he is due in the celebration of a goal, or null while he runs or walks. */
export function celebrationClip(p: PlayerState, state: MatchState, done: number): string | null {
  const c = state.celebration;
  if (!c) return null;
  if (c.beaten.includes(p.id)) return done === 0 && c.t > 0.3 && Math.hypot(p.vx, p.vz) < 1.5 ? 'afl_hands_on_head' : null;
  if (!inHuddle(p, state, c)) return null;
  if (p.id === c.scorerId) return KICKER_CLIPS[done % KICKER_CLIPS.length];
  return MATE_CLIPS[(done + c.mates.indexOf(p.id)) % MATE_CLIPS.length];
}

function drawCelebration(view: PlayerView, p: PlayerState, state: MatchState): void {
  if (!view.motion) return;
  if (!state.celebration) {
    if (view.celebrated) { view.motion.follow(null); view.celebrated = 0; }
    return;
  }
  if (view.motion.move) return;
  const clip = celebrationClip(p, state, view.celebrated);
  if (clip && view.motion.playMove(clip)) view.celebrated++;
}

const sideOf = (state: MatchState, id: number): TeamId | null => state.players.find((p) => p.id === id)?.team ?? null;

/** Where an interchange player waits: in a row outside the far boundary line, his side's end of the benches. */
export function benchSpot(slot: number, team: TeamId): { x: number; z: number; facing: number } {
  const x = (team === 0 ? -1 : 1) * (14 + (slot % 5) * 1.35);
  return { x, z: -(lineAt(x) + 1.2), facing: Math.PI / 2 };
}

const SQUAD_ON_FIELD = 18;

/** The five on the bench, watching, and on their toes when their side kicks a goal. */
function drawOnTheBench(
  view: PlayerView, p: { id: number; team: TeamId; slot?: number }, dt: number, scored: TeamId | null,
  camera: THREE.Camera | undefined, lod: [number, number],
): void {
  for (const o of [view.ring, view.targetRing, view.flashRing, view.chevron]) o.visible = false;
  // The lowest graphics setting leaves them out, as it does the crowd.
  // Nor is a man of the eighteen here: in practice he is simply not needed.
  view.root.visible = !!view.motion && !!camera && lod !== LOD_DISTANCES.performance && slotOf(p) >= SQUAD_ON_FIELD;
  if (!view.root.visible || !view.motion || !camera) return;
  const at = benchSpot(slotOf(p), p.team);
  const cheering = scored === p.team;
  if (cheering && view.celebrated === 0) {
    view.motion.playMove(p.id % 2 ? 'afl_applaud' : 'afl_goal_roar', ((p.id * 3) % 10) / 40);
    view.celebrated = 1;
  } else if (!view.motion.move) {
    view.motion.playMove(cheering ? 'afl_applaud' : 'staff_stand', cheering ? 0 : ((p.id * 7) % 10) / 14);
  }
  if (scored === null) view.celebrated = 0;
  view.motion.update(dt, { vx: 0, vz: 0, facing: at.facing }, 'None', 'move', -1);
  view.root.position.set(at.x, 0, at.z);
  view.root.rotation.y = playerModelYaw(at.facing);
  view.shadow.position.y = 0.02;
  if (view.lodKits.length) {
    const level = pickLodLevel(lodDistance(camera, view.root.position), lod);
    if (level !== view.lodLevel) { setLodLevel(view.lodKits, level); view.lodLevel = level; }
  }
  view.mixer.update(dt);
}

export const SWITCH_FLASH_TIME = 0.35;

export interface TargetRings {
  /** Which assist ring to show on the human carrier's option (or none). */
  mode: 'none' | 'hand' | 'kick';
  handId: number;
  kickId: number;
}

export interface SwitchFlash {
  id: number;
  /** Seconds REMAINING of the flash (counts down from SWITCH_FLASH_TIME). */
  remaining: number;
}

export function syncPlayerViews(
  views: Map<number, PlayerView>,
  state: MatchState,
  dt: number,
  celebrating: boolean,
  controlledId: number | null = null,
  markersOn = true,
  targets: TargetRings = { mode: 'none', handId: -1, kickId: -1 },
  flash: SwitchFlash = { id: -1, remaining: 0 },
  camera?: THREE.Camera,
  lodDistances: [number, number] = LOD_DISTANCES.high,
  humanKickCharge = 0,
  /** Seconds since the last simulation tick: bodies are drawn that much further on, so motion is even. */
  ahead = 0,
): void {
  const now = performance.now() / 1000;
  const spoiler = pickSpoiler(state);
  for (const p of state.players) {
    const view = views.get(p.id);
    if (!view) continue;
    if (p.onBench) {
      drawOnTheBench(view, p, dt, state.celebration ? sideOf(state, state.celebration.scorerId) : null, camera, lodDistances);
      continue;
    }
    view.root.visible = true;

    // team rings — the quickest way to read who is who from the broadcast cam
    if (!markersOn) {
      view.ring.visible = false;
    } else {
      // One ring, under the man being played. Kits tell the rest apart, and a ring each hid the football.
      view.ring.visible = p.id === controlledId;
      if (p.id === controlledId) {
        view.ring.material.color.setHex(0xffd23f);
        view.ring.material.opacity = 0.95;
        view.ring.scale.setScalar(1 + 0.16 * Math.sin(now * 5));
      }
    }

    // pass-assist target rings (cyan handpass / orange kick)
    {
      const wantId =
        targets.mode === 'hand' ? targets.handId : targets.mode === 'kick' ? targets.kickId : -1;
      if (wantId === p.id) {
        view.targetRing.visible = true;
        view.targetRing.material.color.setHex(targets.mode === 'hand' ? 0x35e0ff : 0xff8c1a);
        view.targetRing.material.opacity = 0.75 + 0.25 * Math.sin(now * 6);
        view.targetRing.scale.setScalar(1 + 0.07 * Math.sin(now * 6));
      } else {
        view.targetRing.visible = false;
      }
    }

    // switch flash — a thin white ring that closes on the new man
    if (flash.id === p.id && flash.remaining > 0) {
      const age = SWITCH_FLASH_TIME - flash.remaining;
      const k = Math.min(1, Math.max(0, age / SWITCH_FLASH_TIME));
      view.flashRing.visible = true;
      view.flashRing.material.opacity = 0.7 * (1 - k);
      view.flashRing.scale.setScalar(1.7 - 0.7 * k);
    } else {
      view.flashRing.visible = false;
    }

    // overhead chevron on YOUR man — readable even inside a scrum
    view.chevron.visible = controlledId !== null && p.id === controlledId;
    if (view.chevron.visible) {
      view.chevron.position.y = 2.42 + 0.09 * Math.sin(now * 4);
      view.chevron.rotation.y = now * 2.2;
    }

    if ((p.missedTackles ?? 0) !== view.missedTackles) {
      if ((p.missedTackles ?? 0) > view.missedTackles) triggerOneShot(view, 'missed_tackle');
      view.missedTackles = p.missedTackles ?? 0;
    }
    if ((p.fends ?? 0) !== view.fends) {
      if ((p.fends ?? 0) > view.fends) view.motion?.playToContact(p.fendLeft ? `${FEND_CLIP}_left` : FEND_CLIP, 0.1);
      view.fends = p.fends ?? 0;
    }
    if ((p.leaps ?? 0) !== view.leaps) {
      // From the crouch, so his hand is up when the ball comes down.
      if ((p.leaps ?? 0) > view.leaps && !view.motion?.playMove(RUCK_CLIP)) triggerOneShot(view, 'mark_speccy');
      view.leaps = p.leaps ?? 0;
    }

    drawCelebration(view, p, state);
    if (spoiler?.id === p.id && view.motion && !view.motion.move) view.motion.playToContact(SPOIL_CLIP, spoiler.eta);

    const b = state.ball;
    if (view.motion) {
      // Arena Motion Engine path: engine selects clip + phase every frame.
      const celebratingThis = celebrating && b.holderId === p.id;
      const disposal = pickDisposalTiming(p, b, celebratingThis, p.id === controlledId ? humanKickCharge : 0);
      let ballState = pickBallState(p, b);
      let intent = disposal.intent;
      let secondsUntilContact = disposal.secondsUntilContact;
      if (secondsUntilContact <= 0 && !celebratingThis && b.mode === 'loose') {
        const approach = pickApproachTiming(p, state);
        if (!approach && spoiler?.manId === p.id && spoiler.eta <= MARK_WINDUP_S) {
          // Both go up for it, whoever is a step closer.
          ballState = 'Aerial';
          intent = MARK_INTENT[markStyle(spoiler.height)];
          secondsUntilContact = Math.max(0.05, spoiler.eta);
        }
        if (approach) {
          ballState = approach.ballState;
          intent = approach.intent;
          secondsUntilContact = approach.secondsUntilContact;
        }
      }
      void pickIntent;
      view.motion.update(dt, p, ballState, intent, secondsUntilContact);
    } else {
      // Legacy path: hand-written anim names + crossfade.
      const anim = chooseAnim(p, view, b, false, celebrating);
      if (
        view.current !== 'kick' &&
        view.current !== 'handball' &&
        view.current !== 'tackle' &&
        view.current !== 'mark_jump' &&
        view.current !== 'hit_deck' &&
        view.current !== 'tackled_forward' &&
        view.current !== 'tackled_back' &&
        view.current !== 'missed_tackle' ||
        view.actions.get(view.current)?.isRunning() === false
      ) {
        playAnim(view, anim);
      }
    }

    view.root.position.set(p.x + p.vx * ahead, p.y, p.z + p.vz * ahead);
    if (camera && view.lodKits.length) {
      const dist = lodDistance(camera, view.root.position);
      const level = pickLodLevel(dist, lodDistances);
      if (level !== view.lodLevel) {
        setLodLevel(view.lodKits, level);
        view.lodLevel = level;
      }
    }
    // shadow stays on the turf and fades as the player leaves it
    const jump = Math.max(0, p.y);
    view.shadow.position.y = 0.02 - p.y;
    view.shadow.material.opacity = Math.max(0.09, 0.42 - jump * 0.24);
    view.shadow.scale.setScalar(1 + jump * 0.35);
    // the shipped squad glTF (gaelic_player.glb) faces +Z; sim facing is radians where 0 = +x
    view.root.rotation.y = playerModelYaw(p.facing);
    view.hold.restore();
    view.mixer.update(dt);
    view.motion?.drawLegs(dt);
    holdBall(view, dt, b.mode === 'held' && b.holderId === p.id && !p.down
      && !p.disposalWindup && !(p.id === controlledId && humanKickCharge > 0), Math.hypot(p.vx, p.vz), p.disposalWindup?.kind === 'handball');
    // Planted-foot IK (experimental, ?plantik=1) — re-solve legs post-pose.
    view.motion?.plantIk(dt, view.root, Math.cos(p.facing), Math.sin(p.facing));
  }
}

/** Moves in which the ball leaves his hands, or he needs an arm for something else. */
const RELEASE_MOVES = /punt|kick|snap|set_shot|handball|hand_pass|bounce|fall|tackle|fend/;

function holdBall(view: PlayerView, dt: number, hasIt: boolean, speed: number, handball: boolean): void {
  const move = view.motion?.move ?? '';
  const fending = move.startsWith(FEND_CLIP);
  if (fending) view.hold.oneHand = move === FEND_CLIP ? 'l' : 'r'; // tucked in the hand that is not fending
  else view.hold.oneHand = handball ? 'l' : 'r';                   // a handball is punched off the left hand
  view.hold.apply(dt, hasIt && !fending && !/bounce/.test(move), speed);
}

/** A spoil by a man nobody saw coming: show him from the moment his fist gets there. */
export function triggerSpoil(view: PlayerView | undefined): void {
  if (view?.motion && view.motion.move !== SPOIL_CLIP) view.motion.playToContact(SPOIL_CLIP, 0.05);
}

export function triggerOneShot(view: PlayerView, anim: PlayerAnim): void {
  if (view.motion) {
    view.motion.forceOneShot(anim);
    return;
  }
  playAnim(view, anim, 0.08);
}

/** Both men's part in a tackle. `carrierId` is whoever had the ball going into it. */
export function triggerTackle(views: Map<number, PlayerView>, state: MatchState, tacklerId: number, carrierId: number | null): void {
  const tackler = state.players.find((p) => p.id === tacklerId);
  const carrier = state.players.find((p) => p.id === carrierId);
  const on = views.get(tacklerId);
  if (on) triggerOneShot(on, 'tackle');
  const under = carrier ? views.get(carrier.id) : undefined;
  if (under && tackler && carrier && carrier.down) triggerOneShot(under, fallsBackwards(tackler, carrier) ? 'tackled_back' : 'tackled_forward');
}

/** Sync player meshes to an immutable ReplayFrame during slow-mo instant replay (#695). */
export function syncReplayPlayerViews(
  views: Map<number, PlayerView>,
  frame: import('./replayBuffer').ReplayFrame,
  dt: number,
  camera?: THREE.Camera,
  lodDistances: [number, number] = LOD_DISTANCES.high
): void {
  for (const p of frame.players) {
    const view = views.get(p.id);
    if (!view) continue;
    if (p.onBench) {
      drawOnTheBench(view, { id: p.id, team: p.id >= 100 ? 1 : 0, slot: p.slot }, dt, null, camera, lodDistances);
      continue;
    }
    view.root.visible = true;
    view.ring.visible = false;
    view.targetRing.visible = false;
    view.flashRing.visible = false;
    view.chevron.visible = false;

    const speed = Math.hypot(p.vx, p.vz);
    if (view.motion) {
      const ballState = frame.ball.holderId === p.id ? 'Possessed' : 'None';
      const intent = speed > 6.2 ? 'sprint' : 'move';
      view.motion.follow(p.move ?? null);
      view.motion.update(dt, p, ballState, intent, -1);
    } else {
      const anim: PlayerAnim =
        frame.ball.holderId === p.id && speed > 1.2 ? 'run_ball' :
        speed > 6.2 ? 'sprint' :
        speed > 3.2 ? 'run' :
        speed > 0.8 ? 'walk' : 'idle';
      playAnim(view, anim);
    }

    view.root.position.set(p.x, p.y, p.z);
    if (camera && view.lodKits.length) {
      const dist = lodDistance(camera, view.root.position);
      const level = pickLodLevel(dist, lodDistances);
      if (level !== view.lodLevel) {
        setLodLevel(view.lodKits, level);
        view.lodLevel = level;
      }
    }
    const jump = Math.max(0, p.y);
    view.shadow.position.y = 0.02 - p.y;
    view.shadow.material.opacity = Math.max(0.09, 0.42 - jump * 0.24);
    view.shadow.scale.setScalar(1 + jump * 0.35);
    view.root.rotation.y = playerModelYaw(p.facing);
    view.hold.restore();
    view.mixer.update(dt);
    view.motion?.drawLegs(dt);
    holdBall(view, dt, frame.ball.holderId === p.id && !RELEASE_MOVES.test(p.move?.clip ?? ''), speed, false);
  }
}
