/**
 * Puts a carrier's hands on the ball. The clips swing his arms as if he had nothing in them, which left the
 * ball hanging in the air between two hands well apart from it.
 *
 * Both arms are drawn in so the palms sit either side of a ball held in front of the stomach. It runs after the
 * mixer and the legs; like the legs, the clip's own pose is put back (`restore`) before the mixer runs again.
 */
import * as THREE from 'three';

/**
 * The hold, in metres and seconds, kept in Sprite Forge as motion_recipes/aussie/hold_ball.json: where the middle of
 * the ball is from the chest joint, half the ball's width, wrist to the middle of the palm, how long he takes to bring
 * it in and to let the arms go, and how much of the clip's own arm swing the ball keeps.
 */
export const HOLD = {
  standing: { ahead: 0.33, down: 0.22 }, running: { ahead: 0.36, down: 0.17 },
  half_ball: 0.105, palm: 0.085, take_s: 0.28, leave_s: 0.12, arm_swing_kept: 0.1,
};

const Y = new THREE.Vector3(0, 1, 0);

interface Arm { upper: THREE.Object3D; fore: THREE.Object3D; hand: THREE.Object3D; side: 1 | -1; toHand: THREE.Quaternion }

export class HoldBall {
  /** 0 the clip's arms, 1 both hands on the ball. */
  weight = 0;
  /** Where the ball goes while only one hand has it. */
  oneHand: 'l' | 'r' = 'r';
  private readonly arms: Arm[] = [];
  private readonly chest: THREE.Object3D | undefined;
  private readonly clean: { bone: THREE.Object3D; q: THREE.Quaternion }[] = [];
  private touched = false;

  /** Build while the skeleton is still in its rest pose. */
  constructor(private readonly root: THREE.Object3D) {
    root.updateMatrixWorld(true);
    this.chest = root.getObjectByName('spine_03');
    const at = (name: string) => root.getObjectByName(name)?.getWorldPosition(new THREE.Vector3());
    for (const [s, side] of [['l', 1], ['r', -1]] as const) {
      const upper = root.getObjectByName(`upperarm_${s}`);
      const fore = root.getObjectByName(`lowerarm_${s}`);
      const hand = root.getObjectByName(`hand_${s}`);
      const wrist = at(`hand_${s}`), middle = at(`middle_01_${s}`), index = at(`index_01_${s}`), little = at(`pinky_01_${s}`);
      if (!upper || !fore || !hand || !wrist || !middle || !index || !little) continue;
      // The hand's own axes at rest: along the fingers, across to the index finger, and out of the palm.
      const along = middle.sub(wrist).normalize();
      const across = index.sub(little);
      const palm = new THREE.Vector3().crossVectors(along, across).multiplyScalar(side).normalize();
      this.arms.push({ upper, fore, hand, side, toHand: basis(along, palm).invert().multiply(hand.getWorldQuaternion(new THREE.Quaternion())) });
      for (const bone of [upper, fore, hand]) this.clean.push({ bone, q: new THREE.Quaternion() });
    }
  }

  restore(): void {
    if (this.touched) for (const c of this.clean) c.bone.quaternion.copy(c.q);
    this.touched = false;
  }

  apply(dt: number, holding: boolean, speed: number): void {
    this.weight = holding ? Math.min(1, this.weight + dt / HOLD.take_s) : Math.max(0, this.weight - dt / HOLD.leave_s);
    if (this.weight <= 0 || !this.chest || this.arms.length < 2) return;
    for (const c of this.clean) c.q.copy(c.bone.quaternion);
    this.touched = true;
    const w = this.weight * this.weight * (3 - 2 * this.weight);
    this.root.updateMatrixWorld(true);
    const turn = this.root.getWorldQuaternion(new THREE.Quaternion());
    const size = this.root.getWorldScale(new THREE.Vector3()).x;
    const out = (x: number, y: number, z: number) => new THREE.Vector3(x, y, z).applyQuaternion(turn);
    const run = Math.min(1, speed / 4);
    const [l, r] = this.arms.map((a) => a.hand.getWorldPosition(new THREE.Vector3()));
    const swing = l.sub(r).dot(out(0, 0, 1)) * HOLD.arm_swing_kept;
    const ball = this.chest.getWorldPosition(new THREE.Vector3())
      .add(out(swing, -(HOLD.standing.down + (HOLD.running.down - HOLD.standing.down) * run), HOLD.standing.ahead + (HOLD.running.ahead - HOLD.standing.ahead) * run).multiplyScalar(size));
    for (const arm of this.arms) {
      const along = out(-arm.side * 0.25, -0.2, 1).normalize();
      const palm = out(-arm.side, 0.12, 0).normalize();
      const wrist = ball.clone().addScaledVector(palm, -HOLD.half_ball * size).addScaledVector(along, -HOLD.palm * size);
      this.reach(arm, wrist, out(arm.side * 0.55, -0.8, -0.45), w);
      const world = basis(along, palm).multiply(arm.toHand);
      arm.hand.parent!.updateWorldMatrix(true, false);
      const local = arm.hand.parent!.getWorldQuaternion(new THREE.Quaternion()).invert().multiply(world);
      arm.hand.quaternion.slerp(local, w);
    }
    this.root.updateMatrixWorld(true);
  }

  /** Bend the arm so the wrist gets to `target`, elbow out towards `pole`. */
  private reach(arm: Arm, target: THREE.Vector3, pole: THREE.Vector3, w: number): void {
    const s = arm.upper.getWorldPosition(new THREE.Vector3());
    const e = arm.fore.getWorldPosition(new THREE.Vector3());
    const h = arm.hand.getWorldPosition(new THREE.Vector3());
    const a = s.distanceTo(e), b = e.distanceTo(h);
    const to = target.clone().sub(s);
    const d = Math.min(to.length(), (a + b) * 0.985);
    to.normalize();
    const along = (a * a - b * b + d * d) / (2 * d);
    const off = Math.sqrt(Math.max(0, a * a - along * along));
    const side = pole.clone().addScaledVector(to, -pole.dot(to)).normalize();
    const elbow = s.clone().addScaledVector(to, along).addScaledVector(side, off);
    const wrist = s.clone().addScaledVector(to, d);
    aim(arm.upper, e.sub(s), elbow.clone().sub(s), w);
    const e2 = arm.fore.getWorldPosition(new THREE.Vector3());
    const h2 = arm.hand.getWorldPosition(new THREE.Vector3());
    aim(arm.fore, h2.sub(e2), wrist.sub(elbow), w);
  }
}

/** A frame with x along the fingers and z out of the palm. */
function basis(along: THREE.Vector3, palm: THREE.Vector3): THREE.Quaternion {
  const x = along.clone().normalize();
  const z = palm.clone().addScaledVector(x, -palm.dot(x)).normalize();
  const y = new THREE.Vector3().crossVectors(z, x);
  return new THREE.Quaternion().setFromRotationMatrix(new THREE.Matrix4().makeBasis(x, y.lengthSq() ? y : Y, z));
}

/** Turn a bone so that what pointed along `from` points along `to`, by the share `w`. */
function aim(bone: THREE.Object3D, from: THREE.Vector3, to: THREE.Vector3, w: number): void {
  const turn = new THREE.Quaternion().setFromUnitVectors(from.normalize(), to.normalize());
  const world = turn.multiply(bone.getWorldQuaternion(new THREE.Quaternion()));
  bone.quaternion.slerp(bone.parent!.getWorldQuaternion(new THREE.Quaternion()).invert().multiply(world), w);
  bone.updateWorldMatrix(false, true);
}
