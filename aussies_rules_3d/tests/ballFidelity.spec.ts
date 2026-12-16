import { describe, expect, it } from 'vitest';
import * as THREE from 'three';
import { readFileSync } from 'node:fs';
import { BALL_RADIUS, launchHandball, launchKick, stepBall } from '../src/sim/ball';
import { BallReadability, ballPresentation, heldCradleQuaternion, leatherHexForTime } from '../src/render/ballReadability';
import BALL_RENDER from '../src/render/ballRender.json';
import { advanceTumble, rollingTumbleRate } from '../src/sim/sharedBall';
import { BallState } from '../src/rules/types';

function makeLooseBall(over: Partial<BallState> = {}): BallState {
  return {
    x: 0,
    y: 1.0,
    z: 0,
    vx: 0,
    vy: 0,
    vz: 0,
    spin: 0,
    tumble: 0,
    mode: 'loose',
    holderId: null,
    kickedById: 1,
    kickedFromX: 0,
    kickedFromZ: 0,
    kickDistance: 0,
    kickedAt: 0,
    touched: false,
    bounced: false,
    lastDisposal: 'kick',
    handballedById: null,
    ...over,
  };
}

describe('AFL oval ball fidelity & motion (#694 / #677)', () => {
  it('ships an oval Sherrin GLB at the profile ratio, long axis +X', () => {
    const buf = readFileSync(new URL('../public/assets/ball.glb', import.meta.url));
    const jsonLen = buf.readUInt32LE(12);
    const gltf = JSON.parse(buf.subarray(20, 20 + jsonLen).toString('utf8'));
    const pos = gltf.accessors[0];
    const spanX = pos.max[0] - pos.min[0];
    const spanY = pos.max[1] - pos.min[1];
    const spanZ = pos.max[2] - pos.min[2];
    // 280 mm by 175 mm is axis_ratio 1.60. The old mesh was forced past 1.60
    // so a strict greater-than passed; the profile is the ball.
    expect(spanX / spanY).toBeCloseTo(1.6, 2);
    expect(spanX / spanZ).toBeCloseTo(1.6, 2);
    expect(spanX).toBeGreaterThan(spanY);
    const names = gltf.materials.map((m: { name: string }) => m.name);
    expect(names.filter((n: string) => n === 'seam')).toHaveLength(4);
    expect(names).toContain('lace');
    expect(names[0]).toBe('leather');
  });

  it('applies deterministic spin curve and aerodynamic drag in flight', () => {
    const bx = makeLooseBall({ vx: 22, vy: 8, vz: 0, spin: 1.0 });
    const bz = makeLooseBall({ vx: 22, vy: 8, vz: 0, spin: -1.0 });
    for (let i = 0; i < 45; i++) {
      stepBall(bx, 1 / 60, () => 0.5);
      stepBall(bz, 1 / 60, () => 0.5);
    }
    expect(Math.abs(bx.z)).toBeGreaterThan(0.15);
    expect(bz.z).toBeCloseTo(-bx.z, 5);
    expect(bx.vx).toBeLessThan(22);
  });

  it('simulates deterministic oval ground bounces and rolling rest', () => {
    const run = () => {
      const b = makeLooseBall();
      launchKick(b, 0, 1.0, 0, 1, 0.2, 0.6, 0.9, () => 0.25);
      let bounces = 0;
      for (let i = 0; i < 360; i++) {
        const res = stepBall(b, 1 / 60, () => 0.25);
        if (res.bounced) bounces++;
      }
      return { bounces, x: b.x, y: b.y, z: b.z, vx: b.vx, vy: b.vy, vz: b.vz };
    };
    const r1 = run();
    const r2 = run();
    expect(r1).toEqual(r2);
    expect(r1.bounces).toBeGreaterThanOrEqual(1);
    expect(r1.y).toBeGreaterThanOrEqual(BALL_RADIUS);

    const hb = makeLooseBall();
    launchHandball(hb, 0, 1.0, 0, 0, 1, 0.5, () => 0.5);
    expect(hb.vz).toBeGreaterThan(5);
    expect(hb.spin).toBe(0);
  });

  it('sizes the readability policy from the ball profile, not from a typed-in diameter (#694)', () => {
    // 175 mm across, from params/ball_aussie_oval.txt.
    const policy = ballPresentation(30, 46, 720);
    const metresPerPixel = 2 * 30 * Math.tan((46 * Math.PI) / 360) / 720;
    expect(policy.minorPixels).toBeCloseTo((0.175 * policy.scale) / metresPerPixel, 6);
    expect(policy.minorPixels / (0.167 * policy.scale / metresPerPixel)).toBeCloseTo(0.175 / 0.167, 6);
  });

  it('hides the round locator sprite in normal views so the oval mesh reads cleanly, showing it only when tiny', () => {
    const scene = new THREE.Scene();
    const ballMesh = new THREE.Group();
    const readability = new BallReadability(scene, ballMesh);
    const camera = new THREE.PerspectiveCamera(46, 16 / 9, 0.5, 1600);
    camera.position.set(0, 10, 30);
    camera.lookAt(0, 0, 0);
    camera.updateMatrixWorld(true);

    // At ~31.6 m, minorPixels >= 6.0 -> locator must stay hidden so no round circle obscures the oval
    ballMesh.position.set(0, 1, 0);
    readability.update(ballMesh, camera, 720, true);
    expect(readability.minorPixels).toBeGreaterThanOrEqual(5.5);
    expect(readability.locator.visible).toBe(false);

    // At 150 m, ball minorPixels drops below 5.5 -> locator becomes visible as a distant aid
    camera.position.set(0, 30, 150);
    camera.lookAt(0, 0, 0);
    camera.updateMatrixWorld(true);
    expect(ballPresentation(150, 46, 720).minorPixels).toBeLessThan(5.5);
    readability.update(ballMesh, camera, 720, true);
    expect(readability.locator.visible).toBe(true);
  });

  it('spins the drawn oval at the ball\'s tumble rate, not at a frame-rate guess (#694)', () => {
    const scene = new THREE.Scene();
    const ballMesh = new THREE.Group();
    const readability = new BallReadability(scene, ballMesh);
    const dt = 1 / 60;

    // One turn per 4.5 m of travel: at 20 m/s that is 1.4 * 20 / 60 rad per frame.
    // spin 0 so the only rotation is the tumble, which makes the angle readable.
    const flying = makeLooseBall({ y: 3, vx: 20, vy: 4, vz: 0, spin: 0 });
    readability.updateTransform(ballMesh, flying, dt);
    const before = ballMesh.quaternion.clone();
    readability.updateTransform(ballMesh, flying, dt);
    const swept = before.angleTo(ballMesh.quaternion);
    expect(swept).toBeCloseTo(advanceTumble(0, 1.4, 20, dt), 5);
    expect(swept).toBeGreaterThan(0.4);   // 4.5 turns a second is visible spin
    expect(swept).toBeLessThan(0.6);

    // ... and it is not aliased by the frame rate: half the dt is half the angle.
    const fast = new THREE.Group();
    readability.updateTransform(fast, flying, dt / 2);
    const half = fast.quaternion.clone();
    readability.updateTransform(fast, flying, dt / 2);
    expect(half.angleTo(fast.quaternion)).toBeCloseTo(swept / 2, 4);
  });

  it('rolls the drawn oval once per circumference of the short axis', () => {
    const scene = new THREE.Scene();
    const ballMesh = new THREE.Group();
    const readability = new BallReadability(scene, ballMesh);
    // On the ground and travelling: the rolling branch. Short semi-axis 0.0875 m,
    // so 2 m/s is 2 / 0.0875 = 22.9 rad/s, i.e. one turn per 0.55 m.
    const rolling = makeLooseBall({ y: 0.15, vx: 2, vy: 0, vz: 0, spin: 0 });
    readability.updateTransform(ballMesh, rolling, 1 / 60);
    const a = ballMesh.quaternion.clone();
    readability.updateTransform(ballMesh, rolling, 1 / 60);
    expect(a.angleTo(ballMesh.quaternion)).toBeCloseTo(rollingTumbleRate(0.0875) * 2 / 60, 4);
  });

  it('points the long axis along travel and cradles laces-up in the hand', () => {
    const scene = new THREE.Scene();
    const ballMesh = new THREE.Group();
    const readability = new BallReadability(scene, ballMesh);
    const alongX = makeLooseBall({ y: 3, vx: 18, vz: 0, spin: 0 });
    readability.updateTransform(ballMesh, alongX, 0);
    const longX = new THREE.Vector3(1, 0, 0).applyQuaternion(ballMesh.quaternion);
    expect(longX.x).toBeGreaterThan(0.98);

    const alongZ = new BallReadability(scene, new THREE.Group());
    const zMesh = new THREE.Group();
    alongZ.updateTransform(zMesh, makeLooseBall({ y: 3, vx: 0, vz: 18, spin: 0 }), 0);
    const longZ = new THREE.Vector3(1, 0, 0).applyQuaternion(zMesh.quaternion);
    expect(longZ.z).toBeGreaterThan(0.98);

    const held = heldCradleQuaternion(0);
    const nose = new THREE.Vector3(1, 0, 0).applyQuaternion(held);
    const lace = new THREE.Vector3(0, 1, 0).applyQuaternion(held);
    expect(nose.x).toBeGreaterThan(0.9);
    expect(nose.y).toBeGreaterThan(0.2);
    expect(nose.y).toBeLessThan(0.4);
    expect(lace.y).toBeGreaterThan(0.9);

    const sideOn = heldCradleQuaternion(Math.PI / 2);
    expect(new THREE.Vector3(1, 0, 0).applyQuaternion(sideOn).z).toBeGreaterThan(0.9);
    expect(new THREE.Vector3(0, 1, 0).applyQuaternion(sideOn).y).toBeGreaterThan(0.9);
  });

  it('paints red leather by day and the yellow night ball at dusk', () => {
    const scene = new THREE.Scene();
    const leather = new THREE.Mesh(
      new THREE.SphereGeometry(0.1, 4, 3),
      new THREE.MeshStandardMaterial({ name: 'leather', color: 0xffffff }),
    );
    const seam = new THREE.Mesh(
      new THREE.SphereGeometry(0.1, 4, 3),
      new THREE.MeshStandardMaterial({ name: 'seam', color: 0x221111 }),
    );
    const group = new THREE.Group();
    group.add(leather, seam);
    const readability = new BallReadability(scene, group, 'midday');
    const painted = () => (leather.material as THREE.MeshStandardMaterial).color.getHexString();
    expect(painted()).toBe(BALL_RENDER.leatherColor.replace('#', '').toLowerCase());
    expect(leatherHexForTime('golden')).toBe(BALL_RENDER.leatherColor);
    expect(leatherHexForTime('dusk')).toBe(BALL_RENDER.nightLeatherColor);
    readability.setTimeOfDay('dusk');
    expect(painted()).toBe(BALL_RENDER.nightLeatherColor.replace('#', '').toLowerCase());
    expect((seam.material as THREE.MeshStandardMaterial).color.getHexString()).toBe('221111');
    readability.setTimeOfDay('midday');
    expect(painted()).toBe('a32018');
  });

  it('orients and tumbles the oval ball along flight velocity (including +Z kicks) and in carrier hands', () => {
    const scene = new THREE.Scene();
    const ballMesh = new THREE.Group();
    const readability = new BallReadability(scene, ballMesh);

    // Kick along +Z: ball rotates around local +Z (pitch/tumble), not stuck at zero!
    const bz = makeLooseBall({ x: 5, y: 3, z: 10, vx: 0, vy: 6, vz: 20, spin: 0.8 });
    readability.updateTransform(ballMesh, bz, 1 / 60);
    const q0 = ballMesh.quaternion.clone();
    readability.updateTransform(ballMesh, bz, 1 / 60);
    const q1 = ballMesh.quaternion.clone();
    expect(q0.angleTo(q1)).toBeGreaterThan(0.05);

    // Held ball follows carrier cradle / hand position rather than floating unchanged
    const held = makeLooseBall({ mode: 'held', holderId: 1, x: 12, y: 1.1, z: -4 });
    readability.updateTransform(ballMesh, held, 1 / 60, { x: 12, y: 0, z: -4, facing: Math.PI / 2 });
    expect(Math.hypot(ballMesh.position.x - 12, ballMesh.position.z + 4)).toBeLessThan(0.5);
  });
});
