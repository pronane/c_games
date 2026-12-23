import { beforeAll, describe, expect, it } from 'vitest';
import * as THREE from 'three';
import { clone } from 'three/addons/utils/SkeletonUtils.js';
import type { GLTF } from 'three/addons/loaders/GLTFLoader.js';
import { loadStadiumGeometry } from './stadiumGeometry';
import { gaitFoot, gaitParams } from '../src/motion/runGait';
import { RunningLegs, clipPhaseOffsets } from '../src/render/runningLegs';

let gltf: GLTF;
beforeAll(async () => { gltf = await loadStadiumGeometry('public/assets/afl_player.glb'); }, 60_000);

const DT = 1 / 60;

/** Run one real player in a straight line and record where his ankles are in the world. */
function run(speed: number, clipName: string, seconds = 2) {
  const root = clone(gltf.scene) as THREE.Group;
  const legs = new RunningLegs(root, 3);
  const offsets = clipPhaseOffsets(root, gltf.animations);
  const mixer = new THREE.AnimationMixer(root);
  const clip = gltf.animations.find((c) => c.name === clipName)!;
  const action = mixer.clipAction(clip).play();
  action.paused = true;
  const frames: { l: THREE.Vector3; r: THREE.Vector3; pl: boolean; pr: boolean; trunk: number; stride: number; hip: number }[] = [];
  const at = (n: string) => root.getObjectByName(n)!.getWorldPosition(new THREE.Vector3());
  for (let i = 0; i < seconds / DT; i++) {
    root.position.z += speed * DT;
    legs.advance(DT, { vx: 0, vz: speed, share: 1 });
    action.time = ((legs.phase + offsets.get(clipName)!) % 1) * clip.duration;
    legs.restore();
    mixer.update(DT);
    legs.apply();
    root.updateMatrixWorld(true);
    const l = at('foot_l'), r = at('foot_r'), chest = at('spine_03').sub(at('pelvis'));
    frames.push({ l, r, pl: legs.plantedLeft, pr: legs.plantedRight, trunk: Math.atan2(chest.z, chest.y), stride: Math.abs(l.z - r.z), hip: at('pelvis').y });
  }
  return frames.slice(40);
}

describe('speed-driven running legs', () => {
  it('moves a planted foot back exactly as fast as the body goes forward', () => {
    for (const speed of [1.5, 3, 5, 7, 9]) {
      const g = gaitParams(speed, 0.86);
      const e = 1e-3;
      const back = (gaitFoot(g, 0.05).along - gaitFoot(g, 0.05 + e).along) / e * g.cadence * 0.86;
      expect(back).toBeCloseTo(speed, 2);
    }
  });

  it.each([[2.5, 'jog'], [4.5, 'run'], [5, 'run_ball'], [7, 'mz_aussie_sprint'], [8.5, 'mz_aussie_sprint']] as const)(
    'keeps planted feet still at %s m/s on the shipped player (%s)', (speed, clip) => {
      const f = run(speed, clip);
      let slip = 0, n = 0, stride = 0;
      for (let i = 1; i < f.length; i++) {
        stride = Math.max(stride, f[i].stride);
        for (const [foot, down] of [['l', 'pl'], ['r', 'pr']] as const) {
          if (!f[i][down] || !f[i - 1][down]) continue;
          slip += Math.hypot(f[i][foot].x - f[i - 1][foot].x, f[i][foot].z - f[i - 1][foot].z) / DT;
          n++;
        }
      }
      const trunk = f.reduce((s, x) => s + x.trunk, 0) / f.length;
      const lift = Math.min(...f.map((x) => Math.min(x.l.y, x.r.y)));
      if (process.env.GAIT_PRINT) console.log(speed, clip, { slip: slip / n, stride, trunk, lift, hip: f[5].hip });
      expect(n).toBeGreaterThan(10);
      expect(slip / n).toBeLessThan(0.05);
      expect(stride).toBeLessThan(1.15);
      expect(trunk).toBeGreaterThan(0);
      expect(trunk).toBeLessThan(0.25);
      expect(lift).toBeGreaterThan(0.05);
    });

  it('puts the clip pose back, so nothing builds up while a clip is held still', () => {
    const root = clone(gltf.scene) as THREE.Group;
    const legs = new RunningLegs(root, 0);
    const mixer = new THREE.AnimationMixer(root);
    const action = mixer.clipAction(gltf.animations.find((c) => c.name === 'run')!).play();
    action.paused = true;
    const pose = () => {
      legs.restore();
      mixer.update(DT);
      legs.apply();
      return root.getObjectByName('head')!.getWorldPosition(new THREE.Vector3());
    };
    for (let i = 0; i < 30; i++) legs.advance(DT, { vx: 0, vz: 5, share: 1 });
    root.updateMatrixWorld(true);
    const first = pose();
    for (let i = 0; i < 20; i++) pose();
    expect(pose().distanceTo(first)).toBeLessThan(1e-6);
  });

  it('stands a still player up instead of leaving him crouched', () => {
    const f = run(0, 'jog');
    expect(f[f.length - 1].hip).toBeGreaterThan(0.88);
    expect(f[f.length - 1].trunk).toBeCloseTo(0.07, 2);
    expect(f[f.length - 1].l.distanceTo(f[f.length - 2].l)).toBeLessThan(1e-4);
  });

  it('leaves the pose alone when a kick or a fall owns the legs', () => {
    const root = clone(gltf.scene) as THREE.Group;
    const legs = new RunningLegs(root, 0);
    for (let i = 0; i < 30; i++) legs.advance(DT, { vx: 0, vz: 6, share: 0 });
    const before = root.getObjectByName('thigh_l')!.quaternion.clone();
    legs.apply();
    expect(root.getObjectByName('thigh_l')!.quaternion.equals(before)).toBe(true);
  });
});
