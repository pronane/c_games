import * as THREE from 'three';
import type { BallState, PlayerState } from '../rules/types';

const BALL_REST_HEIGHT = 0.15;
const LOCATOR_THRESHOLD_PX = 5.5;
const _axisY = new THREE.Vector3(0, 1, 0);
const _axisZ = new THREE.Vector3(0, 0, 1);
const _axisX = new THREE.Vector3(1, 0, 0);
const _qYaw = new THREE.Quaternion();
const _qSpinZ = new THREE.Quaternion();
const _qSpiralX = new THREE.Quaternion();

/** Presentation only. Never changes physics radius, pickup or scoring. */
export function ballPresentation(depth: number, fov: number, height: number) {
  const metresPerPixel = 2 * Math.max(0.5, depth) * Math.tan(fov * Math.PI / 360) / Math.max(1, height);
  const scale = Math.min(2.5, Math.max(1, 6 * metresPerPixel / 0.167));
  return { scale, minorPixels: 0.167 * scale / metresPerPixel, locatorMetres: metresPerPixel * 14 };
}

export class BallReadability {
  readonly locator: THREE.Sprite;
  minorPixels = 0;
  private heading = 0;
  private tumbleAngle = 0;
  private spiralAngle = 0;

  constructor(scene: THREE.Scene, ball: THREE.Group) {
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
    ball.traverse((node) => {
      if (node instanceof THREE.Mesh) {
        const materials = Array.isArray(node.material) ? node.material : [node.material];
        for (const mat of materials) {
          if (mat.name === 'leather' && 'color' in mat) {
            (mat as THREE.MeshStandardMaterial).color.set('#f1ce32');
          }
        }
      }
    });
  }

  /**
   * Align the oval Sherrin mesh (`+X` long axis, `+Z` laces in `ball.glb`) to
   * flight direction, drop-punt backspin, ground roll, or carrier hand cradle.
   */
  updateTransform(
    ballMesh: THREE.Group,
    ball: Pick<BallState, 'mode' | 'holderId' | 'x' | 'y' | 'z' | 'vx' | 'vy' | 'vz' | 'spin'>,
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
      this.tumbleAngle = 1.12;
      this.spiralAngle = 0;
      _qYaw.setFromAxisAngle(_axisY, -this.heading);
      _qSpinZ.setFromAxisAngle(_axisZ, this.tumbleAngle);
      ballMesh.quaternion.copy(_qYaw).multiply(_qSpinZ);
      return;
    }

    const pos = looseVisualPos ?? ball;
    ballMesh.position.set(pos.x, pos.y, pos.z);

    if (ball.mode === 'loose') {
      const horiz = Math.hypot(ball.vx, ball.vz);
      if (horiz > 0.2) {
        this.heading = Math.atan2(ball.vz, ball.vx);
      }
      const airborne = ball.y > BALL_REST_HEIGHT + 0.05;
      if (airborne) {
        // End-over-end drop-punt backspin around local +Z, plus spiral around local +X.
        const rate = (horiz / BALL_REST_HEIGHT) * 0.45 + Math.abs(ball.vy) * 0.7;
        this.tumbleAngle += Math.min(28, rate) * dt;
        this.spiralAngle += ball.spin * 6.0 * dt;
      } else if (horiz > 0.08) {
        // Rolling on the turf: forward roll around local +Z.
        this.tumbleAngle -= (horiz / BALL_REST_HEIGHT) * dt;
        this.spiralAngle += ball.spin * 2.5 * dt;
      }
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
    ball.scale.setScalar(0.19 * policy.scale);
    this.minorPixels = policy.minorPixels;
    // Show locator only when tiny (< 5.5 px) so normal views show the unobstructed 3D oval ball.
    this.locator.visible = active && view.z < -camera.near && policy.minorPixels < LOCATOR_THRESHOLD_PX;
    this.locator.position.copy(ball.position);
    this.locator.scale.setScalar(policy.locatorMetres);
  }
}
