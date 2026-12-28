import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import * as THREE from 'three';
import { beforeAll, describe, expect, it } from 'vitest';
import { loadStadiumGeometry } from './stadiumGeometry';
import { HOLD, HoldBall } from '../src/render/holdBall';

/** A carrier's hands are on the ball, not swinging either side of it with the ball in the air between them. */
let root: THREE.Object3D;
beforeAll(async () => { root = (await loadStadiumGeometry('public/assets/afl_player.glb')).scene; }, 60_000);

const at = (name: string) => root.getObjectByName(name)!.getWorldPosition(new THREE.Vector3());
/** Arms flung out, as the running clips have them. */
function fling() {
  root.getObjectByName('upperarm_l')!.rotateZ(0.7);
  root.getObjectByName('upperarm_r')!.rotateZ(-0.9);
  root.updateMatrixWorld(true);
}

describe('holding the ball', () => {
  it('brings both hands to the ball, in front of him, and gives the arms back', () => {
    const hold = new HoldBall(root);
    fling();
    const before = root.getObjectByName('upperarm_l')!.quaternion.clone();
    expect(at('hand_l').distanceTo(at('hand_r'))).toBeGreaterThan(0.6);
    for (const speed of [0, 7]) {
      for (let i = 0; i < 60; i++) { hold.restore(); hold.apply(1 / 60, true, speed); }
      const [l, r] = [at('middle_01_l'), at('middle_01_r')];
      expect(l.distanceTo(r)).toBeGreaterThan(0.12);
      expect(l.distanceTo(r)).toBeLessThan(0.34);
      expect(Math.min(l.z, r.z)).toBeGreaterThan(at('spine_03').z + 0.2);
      expect(l.x).toBeGreaterThan(r.x); // not crossed
    }
    for (let i = 0; i < 60; i++) { hold.restore(); hold.apply(1 / 60, false, 0); }
    expect(hold.weight).toBe(0);
    expect(root.getObjectByName('upperarm_l')!.quaternion.angleTo(before)).toBeLessThan(1e-3);
  });

  it('takes a moment, so the arms never snap', () => {
    const hold = new HoldBall(root);
    let last = at('hand_r');
    for (let i = 0; i < 30; i++) {
      hold.restore();
      hold.apply(1 / 60, true, 0);
      const now = at('hand_r');
      expect(now.distanceTo(last)).toBeLessThan(0.12);
      last = now;
    }
    hold.restore();
  });

  it('is the hold stored in Sprite Forge', () => {
    const recipe = JSON.parse(readFileSync(resolve(__dirname, '../../sprite_forge/motion_recipes/aussie/hold_ball.json'), 'utf8'));
    expect(recipe).toMatchObject(HOLD);
  });
});
