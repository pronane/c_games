import { describe, expect, it } from 'vitest';
import * as THREE from 'three';
import { ledPanels } from '../src/render/scene';
import { FIELD } from '../src/rules/types';
import { loadStadiumGeometry } from './stadiumGeometry';

/** How far beyond the boundary line a point is, towards the stands. */
function beyond(x: number, z: number): number {
  const k = Math.pow(Math.pow(Math.abs(x) / FIELD.boundaryA, FIELD.shapeN) + Math.pow(Math.abs(z) / FIELD.boundaryB, FIELD.shapeN), 1 / FIELD.shapeN);
  return Math.hypot(x, z) * (1 - 1 / k);
}

describe('ad boards round the ground', () => {
  it('stand whole in front of the fence and face the play', async () => {
    const stadium = (await loadStadiumGeometry()).scene;
    stadium.updateMatrixWorld(true);
    const wall = stadium.getObjectByName('FenceWall') as THREE.Mesh;
    const v = new THREE.Vector3();
    let fence = Infinity;
    for (let i = 0; i < wall.geometry.attributes.position.count; i++) {
      v.fromBufferAttribute(wall.geometry.attributes.position, i).applyMatrix4(wall.matrixWorld);
      fence = Math.min(fence, beyond(v.x, v.z));
    }
    for (const p of ledPanels()) {
      for (const end of [-0.5, 0, 0.5]) {
        const off = beyond(p.x + Math.cos(p.yaw) * p.width * end, p.z - Math.sin(p.yaw) * p.width * end);
        expect(off).toBeLessThan(fence);
        expect(off).toBeGreaterThan(1.2); // and clear of the boundary line
      }
      expect(Math.sin(p.yaw) * -p.x + Math.cos(p.yaw) * -p.z).toBeGreaterThan(0);
    }
  });
});
