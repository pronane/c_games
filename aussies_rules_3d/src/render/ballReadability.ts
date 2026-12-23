import * as THREE from 'three';
import type { BallState, PlayerState } from '../rules/types';
import BALL_RENDER from './ballRender.json';
import { AUSSIE_OVAL_BALL_PARAMS, advanceTumble, rollingTumbleRate } from '../sim/sharedBall';
import { activeBallParams } from '../sim/ball';

const BALL_REST_HEIGHT = 0.15;

/**
 * The spin the mesh is drawn with, in the model's units (#694).
 *
 * The renderer draws a real Sherrin, so the rate is the Sherrin's: one turn per
 * 4.5 m of travel (`tumble_rate` 1.4 rad/m, which is the 200-400 rpm a drop punt
 * leaves the boot with) and, on the ground, one turn per circumference of the
 * short axis it rolls on. Both come from `params/ball_aussie_oval.txt` rather
 * than from a formula tuned to look busy, and both go through the same
 * `advanceTumble()` the flight model uses - so when the game switches onto the
 * oval profile, the drawn orientation is already the simulated one.
 *
 * The physics still runs the shipped sphere profile (`ball_aussie.txt`), which
 * has no orientation at all. That is the one number that differs, and it differs
 * on purpose: switching the ball is a capture-first change, drawing it is not.
 *
 * Where the simulated ball *does* carry an orientation - an oval profile in flight -
 * `stepTumble()` below returns the simulation's own angle instead of integrating a
 * second one here, so the drawn ball is the simulated ball rather than a lookalike.
 */
const OVAL_TUMBLE_RATE = AUSSIE_OVAL_BALL_PARAMS.tumbleRate;
const OVAL_ROLL_RATE = rollingTumbleRate(AUSSIE_OVAL_BALL_PARAMS.radius);

/** The drawn ball's short axis, metres: 175 mm across, from the same profile. */
const OVAL_MINOR_DIAMETER = AUSSIE_OVAL_BALL_PARAMS.radius * 2;
const LOCATOR_THRESHOLD_PX = 3.5;
/** Most the drawn ball may be enlarged. At 2.5 it looked like a beach ball beside a player. */
const MAX_ENLARGEMENT = 1.25;
/** Nose up from horizontal when the ball is cradled for a handball. */
export const HELD_NOSE_UP = 0.28;

/**
 * Daytime red, or the yellow night ball when the match is at dusk.
 * Dusk is the night preset this game has; there is no separate floodlit mode.
 */
export function leatherHexForTime(timeOfDay: string | null | undefined): string {
  return timeOfDay === 'dusk' ? BALL_RENDER.nightLeatherColor : BALL_RENDER.leatherColor;
}

/**
 * Quaternion that maps model +X (long axis) onto `longAxis` and model +Y
 * (laces) as close as possible to `laceHint`. The shipped mesh laces are +Y,
 * not +Z: tumble is a rotation around Z, so +Y is the direction that comes
 * over the top.
 */
export function alignModelAxes(longAxis: THREE.Vector3, laceHint: THREE.Vector3): THREE.Quaternion {
  const x = longAxis.clone().normalize();
  const y = laceHint.clone().addScaledVector(x, -laceHint.dot(x));
  if (y.lengthSq() < 1e-8) y.set(0, 0, 1);
  y.normalize();
  const z = new THREE.Vector3().crossVectors(x, y).normalize();
  return new THREE.Quaternion().setFromRotationMatrix(new THREE.Matrix4().makeBasis(x, y, z));
}

/** Handball cradle: long axis along the facing, a little nose-up, laces on top. */
export function heldCradleQuaternion(facing: number): THREE.Quaternion {
  const nose = Math.cos(HELD_NOSE_UP);
  const lift = Math.sin(HELD_NOSE_UP);
  const long = new THREE.Vector3(Math.cos(facing) * nose, lift, Math.sin(facing) * nose);
  return alignModelAxes(long, _axisY);
}
const _axisY = new THREE.Vector3(0, 1, 0);
const _axisZ = new THREE.Vector3(0, 0, 1);
const _axisX = new THREE.Vector3(1, 0, 0);
const _qYaw = new THREE.Quaternion();
const _qSpinZ = new THREE.Quaternion();
const _qSpiralX = new THREE.Quaternion();

/**
 * The drawn orientation after `dt` (#694).
 *
 * Three cases, in order:
 *
 * 1. The simulation carries an orientation and the ball is in flight - an oval
 *    profile - so the angle drawn is `ball.tumble`, exactly. The renderer stops
 *    integrating: one owner, not two.
 * 2. A sphere profile: the simulation has no long axis to turn, so the drawn spin
 *    is integrated here from the profile's tumble rate. This is what draws today's
 *    ball and it is unchanged.
 * 3. Rolling: the shared model advances the tumble only in flight, so a ball on the
 *    turf is integrated here from the roll rate - one turn per circumference of the
 *    short axis - which is a known gap in the model rather than a drawing choice.
 */
export function stepTumble(
  angle: number,
  ball: Pick<BallState, 'y' | 'vx' | 'vz' | 'tumble'>,
  dt: number,
  profile: Readonly<{ axisRatio: number }> = activeBallParams(),
): number {
  const horiz = Math.hypot(ball.vx, ball.vz);
  const airborne = ball.y > BALL_REST_HEIGHT + 0.05;
  if (airborne) {
    if (profile.axisRatio > 1) return ball.tumble;
    return advanceTumble(angle, OVAL_TUMBLE_RATE, horiz, dt);
  }
  if (horiz > 0.08) return advanceTumble(angle, -OVAL_ROLL_RATE, horiz, dt);
  return angle;
}

/** Presentation only. Never changes physics radius, pickup or scoring. */
export function ballPresentation(depth: number, fov: number, height: number) {
  const metresPerPixel = 2 * Math.max(0.5, depth) * Math.tan(fov * Math.PI / 360) / Math.max(1, height);
  // The minor diameter is the part that has to stay readable - an oval seen end-on
  // is a dot - so the policy is written against the profile's short axis rather
  // than a number typed in beside it (#694).
  const scale = Math.min(MAX_ENLARGEMENT, Math.max(1, 6 * metresPerPixel / OVAL_MINOR_DIAMETER));
  return {
    scale,
    minorPixels: OVAL_MINOR_DIAMETER * scale / metresPerPixel,
    locatorMetres: metresPerPixel * 14,
  };
}

export class BallReadability {
  readonly locator: THREE.Sprite;
  minorPixels = 0;
  private heading = 0;
  private tumbleAngle = 0;
  private spiralAngle = 0;
  private readonly ballRoot: THREE.Object3D;

  constructor(scene: THREE.Scene, ball: THREE.Group, timeOfDay: string | null = 'midday') {
    this.ballRoot = ball;
    // Thin hollow reticle shown only when the ball shrinks below readable pixel size.
    let map: THREE.CanvasTexture | null = null;
    if (typeof document !== 'undefined') {
      const canvas = document.createElement('canvas');
      canvas.width = canvas.height = 64;
      const ctx = canvas.getContext('2d');
      if (ctx) {
        ctx.beginPath();
        ctx.arc(32, 32, 25, 0, Math.PI * 2);
        ctx.strokeStyle = 'rgba(21, 21, 21, 0.72)';
        ctx.lineWidth = 7;
        ctx.stroke();
        ctx.strokeStyle = 'rgba(255, 239, 102, 0.85)';
        ctx.lineWidth = 3.5;
        ctx.stroke();
        map = new THREE.CanvasTexture(canvas);
      }
    }
    this.locator = new THREE.Sprite(
      new THREE.SpriteMaterial({
        map,
        depthTest: false,
        depthWrite: false,
      })
    );
    this.locator.renderOrder = 50;
    scene.add(this.locator);
    this.applyLeather(leatherHexForTime(timeOfDay));
  }

  /** Repaint the leather. Seams and laces stay the colours authored on the mesh. */
  setTimeOfDay(timeOfDay: string | null): void {
    this.applyLeather(leatherHexForTime(timeOfDay));
  }

  private applyLeather(hex: string): void {
    this.ballRoot.traverse((node) => {
      if (node instanceof THREE.Mesh) {
        const materials = Array.isArray(node.material) ? node.material : [node.material];
        for (const mat of materials) {
          if (mat.name === 'leather' && 'color' in mat) {
            (mat as THREE.MeshStandardMaterial).color.set(hex);
          }
        }
      }
    });
  }

  /**
   * Align the oval Sherrin mesh (`+X` long axis, `+Y` laces in `ball.glb`) to
   * flight direction, drop-punt backspin, ground roll, or carrier hand cradle.
   */
  updateTransform(
    ballMesh: THREE.Group,
    ball: Pick<BallState, 'mode' | 'holderId' | 'x' | 'y' | 'z' | 'vx' | 'vy' | 'vz' | 'spin' | 'tumble'>,
    dt: number,
    holder?: Pick<PlayerState, 'x' | 'y' | 'z' | 'facing'> | null,
    handWorldPos?: { x: number; y: number; z: number } | null,
    looseVisualPos?: { x: number; y: number; z: number } | null,
  ): void {
    if (ball.mode === 'held' && holder) {
      const cosF = Math.cos(holder.facing);
      const sinF = Math.sin(holder.facing);
      const fallbackX = holder.x + cosF * 0.24 - sinF * 0.22;
      const fallbackY = 1.05 + (holder.y ?? 0);
      const fallbackZ = holder.z + sinF * 0.24 + cosF * 0.22;
      if (
        handWorldPos &&
        Number.isFinite(handWorldPos.x) &&
        Number.isFinite(handWorldPos.y) &&
        Number.isFinite(handWorldPos.z) &&
        Math.hypot(handWorldPos.x - holder.x, handWorldPos.z - holder.z) < 1.6
      ) {
        ballMesh.position.set(handWorldPos.x, handWorldPos.y, handWorldPos.z);
      } else {
        ballMesh.position.set(fallbackX, fallbackY, fallbackZ);
      }
      this.heading = holder.facing;
      this.tumbleAngle = HELD_NOSE_UP;
      this.spiralAngle = 0;
      ballMesh.quaternion.copy(heldCradleQuaternion(holder.facing));
      return;
    }

    const pos = looseVisualPos ?? ball;
    ballMesh.position.set(pos.x, pos.y, pos.z);

    if (ball.mode === 'loose') {
      const horiz = Math.hypot(ball.vx, ball.vz);
      if (horiz > 0.2) {
        this.heading = Math.atan2(ball.vz, ball.vx);
      }
      // End-over-end drop-punt backspin around local +Z, plus spiral around local +X.
      // The angle comes from the simulation when the simulation has one (see
      // stepTumble); otherwise it is integrated from the ball's own rate, not the
      // frame rate.
      // The profile the simulation is actually stepping with, so a capture that asks
      // for the oval draws the oval's angle instead of integrating a sphere's.
      this.tumbleAngle = stepTumble(this.tumbleAngle, ball, dt, activeBallParams());
      const airborne = ball.y > BALL_REST_HEIGHT + 0.05;
      if (airborne) this.spiralAngle += ball.spin * 6.0 * dt;
      else if (horiz > 0.08) this.spiralAngle += ball.spin * 2.5 * dt;
    }

    _qYaw.setFromAxisAngle(_axisY, -this.heading);
    _qSpinZ.setFromAxisAngle(_axisZ, this.tumbleAngle);
    _qSpiralX.setFromAxisAngle(_axisX, this.spiralAngle);
    ballMesh.quaternion.copy(_qYaw).multiply(_qSpinZ).multiply(_qSpiralX);
  }

  update(ball: THREE.Group, camera: THREE.PerspectiveCamera, height: number, active: boolean): void {
    camera.updateMatrixWorld(true);
    const view = ball.position.clone().applyMatrix4(camera.matrixWorldInverse);
    const policy = ballPresentation(-view.z, camera.fov, height);
    ball.scale.setScalar(BALL_RENDER.scale * policy.scale);
    this.minorPixels = policy.minorPixels;
    // Show locator only when tiny (< 3.5 px) so normal views show the unobstructed 3D oval ball.
    this.locator.visible = active && view.z < -camera.near && policy.minorPixels < LOCATOR_THRESHOLD_PX;
    this.locator.position.copy(ball.position);
    this.locator.scale.setScalar(policy.locatorMetres);
  }
}
