import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import * as THREE from 'three';
import { describe, expect, it } from 'vitest';
import { placeGoals } from '../src/render/scene';
import { isOutOfBounds } from '../src/rules/field';
import { FIELD } from '../src/rules/types';

/** The named parts of the shipped stadium, without its meshes. */
function stadium(): THREE.Group {
  const glb = readFileSync(resolve('public/assets/stadium.glb'));
  const json = JSON.parse(glb.subarray(20, 20 + glb.readUInt32LE(12)).toString('utf8')) as
    { nodes: { name: string; translation?: [number, number, number] }[] };
  const group = new THREE.Group();
  for (const n of json.nodes) {
    const o = new THREE.Object3D();
    o.name = n.name;
    if (n.translation) o.position.set(...n.translation);
    group.add(o);
  }
  return group;
}

describe('the goals', () => {
  it('are drawn where the rules and the ball say they are, at both ends', () => {
    const group = stadium();
    expect(placeGoals(group)).toBe(24);
    for (const end of [1, -1]) {
      for (const [name, half] of [['GoalPost.', FIELD.goalPostHalf], ['BehindPost.', FIELD.behindPostHalf]] as const) {
        const posts = group.children.filter((o) => o.name.startsWith(name) && Math.sign(o.position.x) === end);
        expect(posts.map((o) => +o.position.z.toFixed(2)).sort((a, b) => a - b)).toEqual([-half, half]);
        for (const o of posts) expect(o.position.x).toBe(end * FIELD.goalLineX);
      }
    }
  });

  it('stand on the boundary line, with no field behind them', () => {
    expect(isOutOfBounds(FIELD.goalLineX, FIELD.behindPostHalf, 0)).toBe(false);
    expect(isOutOfBounds(FIELD.goalLineX + 0.6, FIELD.behindPostHalf, 0)).toBe(true);
    expect(isOutOfBounds(FIELD.goalLineX + 0.6, 0, 0)).toBe(true);
  });
});
