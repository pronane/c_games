/**
 * Draws the legs, hips and trunk of a running player from his speed (see motion/runGait.ts), and
 * stands him up straight when he stops: the captured idle is a deep crouch.
 * The clip still supplies the arms, and is played in step so they swing against the legs.
 *
 * Runs after the mixer. The mixer skips a bone whose clip value has not changed, so the clip pose
 * is put back (`restore`) before each mixer update; otherwise the change would build up.
 */
import * as THREE from 'three';
import { gaitFoot, gaitHip, gaitParams, wrapPhase } from '../motion/runGait';

const TRUNK = ['pelvis', 'spine_03'] as const;
const LEGS = ['thigh_l', 'calf_l', 'foot_l', 'ball_l', 'thigh_r', 'calf_r', 'foot_r', 'ball_r'] as const;
/** Clips whose arms are used while the legs run. */
export const GAIT_CLIPS = ['jog', 'run', 'run_ball', 'mz_aussie_sprint', 'solo', 'solo_left', 'toe_lift'] as const;
const X_AXIS = new THREE.Vector3(1, 0, 0);
const REACH = 0.985;
/** Standing: hips this high (leg lengths), a slight lean, one foot a little ahead of the other. */
const STAND = { hip: 0.968, lean: 0.07, stagger: 0.07, stance: 1.15 };

interface Rest {
  /** Pose in the player's own space, before any clip. */
  quat: THREE.Quaternion;
  pos: THREE.Vector3;
}

const smoothstep = (x: number): number => {
  const t = Math.min(1, Math.max(0, x));
  return t * t * (3 - 2 * t);
};

export interface GaitDrive {
  /** Speed in the player's own frame, m/s: +x to his left hand or right as the model has it, +z ahead. */
  vx: number;
  vz: number;
  /** 0..1: how much of the legs the gait may own (0 for kicks, tackles, falls). */
  share: number;
}

export class RunningLegs {
  phase: number;
  /** How much of the legs this owns; `moving` is standing (0) to running (1). */
  weight = 0;
  moving = 0;
  plantedLeft = false;
  plantedRight = false;
  private readonly bones = new Map<string, THREE.Object3D>();
  private readonly rest = new Map<string, Rest>();
  private readonly clean: { bone: THREE.Object3D; q: THREE.Quaternion; p: THREE.Vector3 }[] = [];
  private dirX = 0;
  private dirZ = 1;
  private accel = 0;
  private prevSpeed = 0;
  private touched = false;
  readonly ready: boolean;

  /** Build before the first mixer update, while the skeleton is still in its rest pose. */
  constructor(private readonly root: THREE.Object3D, playerIndex: number) {
    this.phase = wrapPhase(playerIndex * 0.381966);
    for (const name of [...TRUNK, ...LEGS]) {
      const bone = root.getObjectByName(name);
      if (!bone) continue;
      this.bones.set(name, bone);
      this.rest.set(name, this.modelPose(bone));
    }
    this.ready = this.bones.size === TRUNK.length + LEGS.length;
    if (!this.ready) return;
    for (const name of ['pelvis', ...LEGS]) {
      this.clean.push({ bone: this.bones.get(name)!, q: new THREE.Quaternion(), p: new THREE.Vector3() });
    }
  }

  /** Pose of a bone relative to the player's root object (scale ignored: bones carry none). */
  private modelPose(bone: THREE.Object3D): Rest {
    const pos = bone.position.clone();
    const quat = bone.quaternion.clone();
    for (let o = bone.parent; o && o !== this.root; o = o.parent) {
      pos.multiply(o.scale).applyQuaternion(o.quaternion).add(o.position);
      quat.premultiply(o.quaternion);
    }
    return { pos, quat };
  }

  /** Put the clip's own pose back. Call before the mixer. */
  restore(): void {
    if (!this.touched) return;
    for (const c of this.clean) {
      c.bone.quaternion.copy(c.q);
      c.bone.position.copy(c.p);
    }
    this.touched = false;
  }

  /** Move the cycle on by one frame. Speeds are world metres per second. */
  advance(dt: number, drive: GaitDrive): void {
    if (!this.ready || dt <= 0) return;
    const scale = this.root.scale.y || 1;
    const vx = drive.vx / scale;
    const vz = drive.vz / scale;
    const speed = Math.hypot(vx, vz);
    const want = drive.share;
    const step = dt / (want < this.weight ? 0.13 : 0.2);
    this.weight += Math.min(step, Math.max(-step, want - this.weight));
    const rawAccel = Math.min(8, Math.max(-8, (speed - this.prevSpeed) / dt));
    this.accel += (rawAccel - this.accel) * Math.min(1, dt * 8);
    this.prevSpeed = speed;
    if (speed > 0.3) this.phase = wrapPhase(this.phase + gaitParams(speed, this.legLength()).cadence * dt);
    const go = smoothstep((speed - 0.3) / 0.7);
    this.moving += (go - this.moving) * (1 - Math.exp(-dt / 0.08));
    if (speed > 0.8) {
      const k = 1 - Math.exp(-dt / 0.06);
      this.dirX += (vx / speed - this.dirX) * k;
      this.dirZ += (vz / speed - this.dirZ) * k;
    }
  }

  private legLength(): number {
    return this.bones.get('calf_l')!.position.length() + this.bones.get('foot_l')!.position.length();
  }

  private anchor: THREE.Vector3 | null = null;
  private held = 0;

  /**
   * Keep one foot where it stood in the world while the body travels over it, as a kicker's standing
   * foot does. Call every frame after `apply` with the root already moved; it eases in and out.
   */
  hold(side: 'l' | 'r', on: boolean, dt: number): void {
    if (!this.ready) return;
    const foot = this.bones.get(`foot_${side}`)!;
    if (!on && this.held <= 0) { this.anchor = null; return; }
    this.root.updateWorldMatrix(true, false);
    const pose = this.modelPose(foot);
    if (!this.anchor) this.anchor = pose.pos.clone().applyMatrix4(this.root.matrixWorld);
    this.held = Math.min(1, Math.max(0, this.held + (on ? dt / 0.05 : -dt / 0.1)));
    this.keepClean();
    const target = this.anchor.clone().applyMatrix4(this.root.matrixWorld.clone().invert());
    target.y = Math.min(pose.pos.y, this.rest.get(`foot_${side}`)!.pos.y + 0.03);
    target.lerpVectors(pose.pos, target, smoothstep(this.held));
    const hip = this.modelPose(this.bones.get(`thigh_${side}`)!.parent!);
    const legs = this.solveLeg(side, hip, target);
    this.bones.get(`thigh_${side}`)!.quaternion.copy(hip.quat.clone().invert().multiply(legs.thigh));
    this.bones.get(`calf_${side}`)!.quaternion.copy(legs.thigh.clone().invert().multiply(legs.calf));
    foot.quaternion.copy(legs.calf.clone().invert().multiply(pose.quat));
  }

  /** Remember the clip's own pose once a frame, before anything here changes it. */
  private keepClean(): void {
    if (this.touched) return;
    for (const c of this.clean) {
      c.q.copy(c.bone.quaternion);
      c.p.copy(c.bone.position);
    }
    this.touched = true;
  }

  /** Thigh and calf directions that put the ankle on `target`, in the player's own space. */
  private solveLeg(side: 'l' | 'r', pelvis: Rest, target: THREE.Vector3): { thigh: THREE.Quaternion; calf: THREE.Quaternion } {
    const rT = this.rest.get(`thigh_${side}`)!;
    const rC = this.rest.get(`calf_${side}`)!;
    const rF = this.rest.get(`foot_${side}`)!;
    const hip = this.bones.get(`thigh_${side}`)!.position.clone().applyQuaternion(pelvis.quat).add(pelvis.pos);
    const line = target.clone().sub(hip);
    const l1 = this.bones.get(`calf_${side}`)!.position.length();
    const l2 = this.bones.get(`foot_${side}`)!.position.length();
    const dist = Math.min(Math.max(line.length(), Math.abs(l1 - l2) + 0.01), (l1 + l2) * REACH);
    line.normalize();
    const along = (l1 * l1 + dist * dist - l2 * l2) / (2 * l1 * dist);
    const pole = new THREE.Vector3(0.06 * (Math.sign(rT.pos.x) || 1), 0.1, 1);
    pole.addScaledVector(line, -pole.dot(line)).normalize();
    const upper = line.clone().multiplyScalar(along).addScaledVector(pole, Math.sqrt(Math.max(0, 1 - along * along)));
    const lower = line.clone().multiplyScalar(dist).addScaledVector(upper, -l1).normalize();
    // Turn each bone the shortest way from its rest direction, so the knee hinge keeps facing ahead.
    return {
      thigh: new THREE.Quaternion().setFromUnitVectors(rC.pos.clone().sub(rT.pos).normalize(), upper).multiply(rT.quat),
      calf: new THREE.Quaternion().setFromUnitVectors(rF.pos.clone().sub(rC.pos).normalize(), lower).multiply(rC.quat),
    };
  }

  /** Reshape the pose the mixer has just written. */
  apply(): void {
    this.plantedLeft = this.plantedRight = false;
    const w = smoothstep(this.weight);
    if (!this.ready || w <= 0.001) return;
    this.keepClean();

    const pelvis = this.bones.get('pelvis')!;
    const leg = this.legLength();
    const ankle = this.rest.get('foot_l')!.pos.y;
    const g = gaitParams(this.prevSpeed, leg);
    const m = this.moving;

    // Trunk: a run leans a little, more when speeding up, and never folds at the waist.
    const hips = this.modelPose(pelvis);
    const chest = this.modelPose(this.bones.get('spine_03')!).pos.sub(hips.pos);
    const trunk = Math.atan2(chest.z, chest.y);
    const lean = STAND.lean + (g.lean - STAND.lean) * m + Math.min(0.12, Math.max(-0.1, this.accel * 0.012)) * m;
    const hipQuat = new THREE.Quaternion().setFromAxisAngle(X_AXIS, lean - trunk).multiply(hips.quat);

    // Hips over the root, at the height the gait asks for.
    const thighL = this.bones.get('thigh_l')!;
    const thighR = this.bones.get('thigh_r')!;
    const hipL = thighL.position.clone().applyQuaternion(hipQuat);
    const hipR = thighR.position.clone().applyQuaternion(hipQuat);
    const hipPos = new THREE.Vector3(
      -(hipL.x + hipR.x) / 2,
      ankle + (STAND.hip + (gaitHip(g, this.phase) - STAND.hip) * m) * leg - (hipL.y + hipR.y) / 2,
      -(hipL.z + hipR.z) / 2,
    );
    const parent = pelvis.parent && pelvis.parent !== this.root
      ? this.modelPose(pelvis.parent) : { pos: new THREE.Vector3(), quat: new THREE.Quaternion() };
    const parentInv = parent.quat.clone().invert();
    pelvis.position.lerp(hipPos.clone().sub(parent.pos).applyQuaternion(parentInv), w);
    pelvis.quaternion.slerp(parentInv.multiply(hipQuat), w);

    for (const side of ['l', 'r'] as const) {
      const f = gaitFoot(g, this.phase + (side === 'l' ? 0 : 0.5));
      const lead = side === 'l' ? STAND.stagger : -STAND.stagger;
      if (f.down && w > 0.5 && m > 0.5) {
        if (side === 'l') this.plantedLeft = true;
        else this.plantedRight = true;
      }
      const thigh = this.bones.get(`thigh_${side}`)!;
      const calf = this.bones.get(`calf_${side}`)!;
      const foot = this.bones.get(`foot_${side}`)!;
      const ball = this.bones.get(`ball_${side}`)!;
      const rT = this.rest.get(`thigh_${side}`)!;
      const rF = this.rest.get(`foot_${side}`)!;
      // Measured from the hips' centre, not the turning hip joint, so a planted foot stays put.
      const target = new THREE.Vector3(
        rT.pos.x * (STAND.stance + (0.75 - 0.35 * g.drive - STAND.stance) * m) + f.along * leg * this.dirX * m,
        ankle + f.up * leg * m,
        (lead + (f.along * this.dirZ - lead) * m) * leg,
      );
      const { thigh: thighQ, calf: calfQ } = this.solveLeg(side, { quat: hipQuat, pos: hipPos }, target);
      const turn = new THREE.Quaternion().setFromAxisAngle(X_AXIS, f.pitch * m * (this.dirZ >= -0.2 ? 1 : 0.4));
      const footQ = turn.multiply(rF.quat);
      thigh.quaternion.slerp(hipQuat.clone().invert().multiply(thighQ), w);
      calf.quaternion.slerp(thighQ.clone().invert().multiply(calfQ), w);
      foot.quaternion.slerp(calfQ.clone().invert().multiply(footQ), w);
      // The toes stay flat on the grass while the heel peels; in the air they follow the foot.
      const rB = this.rest.get(`ball_${side}`)!;
      const ballQ = f.down ? rB.quat.clone() : footQ.clone().multiply(rF.quat.clone().invert().multiply(rB.quat));
      ball.quaternion.slerp(footQ.clone().invert().multiply(ballQ), w);
    }
  }
}

/** Left foot ahead of right over one cycle, reduced to the phase of its main swing. */
function swingPhase(sample: (phase: number) => number): number {
  let c = 0;
  let s = 0;
  for (let i = 0; i < 24; i++) {
    const v = sample(i / 24);
    c += v * Math.cos((2 * Math.PI * i) / 24);
    s += v * Math.sin((2 * Math.PI * i) / 24);
  }
  return Math.atan2(s, c) / (2 * Math.PI);
}

/**
 * For each running clip, the phase to add so its arms match the gait's legs.
 * Samples the clips on `root` and leaves the rest pose as it was.
 */
export function clipPhaseOffsets(root: THREE.Object3D, clips: readonly THREE.AnimationClip[]): Map<string, number> {
  const offsets = new Map<string, number>();
  const left = root.getObjectByName('foot_l');
  const right = root.getObjectByName('foot_r');
  if (!left || !right) return offsets;
  const saved: [THREE.Object3D, THREE.Vector3, THREE.Quaternion, THREE.Vector3][] = [];
  root.traverse((o) => { if (o !== root) saved.push([o, o.position.clone(), o.quaternion.clone(), o.scale.clone()]); });
  const g = gaitParams(5, 0.86);
  const gait = swingPhase((p) => gaitFoot(g, p).along - gaitFoot(g, p + 0.5).along);
  const inv = new THREE.Matrix4();
  const a = new THREE.Vector3();
  const b = new THREE.Vector3();
  for (const clip of clips) {
    if (!(GAIT_CLIPS as readonly string[]).includes(clip.name)) continue;
    const mixer = new THREE.AnimationMixer(root);
    mixer.clipAction(clip).play();
    const own = swingPhase((p) => {
      mixer.setTime(p * clip.duration * 0.9999);
      root.updateMatrixWorld(true);
      inv.copy(root.matrixWorld).invert();
      return left.getWorldPosition(a).applyMatrix4(inv).z - right.getWorldPosition(b).applyMatrix4(inv).z;
    });
    offsets.set(clip.name, wrapPhase(own - gait));
    mixer.stopAllAction();
    mixer.uncacheRoot(root);
  }
  for (const [o, p, q, s] of saved) {
    o.position.copy(p);
    o.quaternion.copy(q);
    o.scale.copy(s);
  }
  return offsets;
}
