import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import * as THREE from 'three';
import { describe, expect, it } from 'vitest';
import { loadStadiumGeometry } from './stadiumGeometry';
import { playerStature, variantPrefixes } from '../src/render/players';

const glb = readFileSync(resolve(__dirname, '../public/assets/afl_player.glb'));
const json = JSON.parse(glb.toString('utf8', 20, 20 + glb.readUInt32LE(12)));
const names: string[] = json.nodes.map((n: { name?: string }) => n.name ?? '');
const triangles = (match: RegExp): number => json.nodes
  .filter((n: { name?: string; mesh?: number }) => n.mesh !== undefined && match.test(n.name ?? ''))
  .reduce((sum: number, n: { mesh: number }) => sum + json.meshes[n.mesh].primitives
    .reduce((s: number, p: { indices: number }) => s + json.accessors[p.indices].count / 3, 0), 0);

describe('shipped squad model (tools/build_sforge_players.py)', () => {
  it('has every part at every level of detail for ten players', () => {
    for (let v = 0; v < 10; v++) {
      for (const part of ['body', 'jersey', 'shorts', 'socks', 'boots']) {
        for (const lod of ['', '_lod1', '_lod2']) expect(names).toContain(`v${v}_${part}${lod}`);
      }
    }
  });

  it('keeps the skeleton and every clip the motion data was measured on', () => {
    expect(json.skins[0].joints).toHaveLength(52);
    expect(json.animations).toHaveLength(49);
    for (const bone of ['pelvis', 'hand_r', 'foot_r', 'index_01_l', 'thumb_03_r']) expect(names).toContain(bone);
  });

  it('stays within its triangle and download budget', () => {
    for (let v = 0; v < 10; v++) {
      expect(triangles(new RegExp(`^v${v}_[a-z]+$`))).toBeLessThan(30_000);
      expect(triangles(new RegExp(`^v${v}_[a-z]+_lod1$`))).toBeLessThan(14_000);
      expect(triangles(new RegExp(`^v${v}_[a-z]+_lod2$`))).toBeLessThan(9_000);
    }
    // Ten players. The owner raised it from 16 MB on 28 December 2026.
    expect(glb.length).toBeLessThan(20_000_000);
  });
});

describe('squad variety', () => {
  it('reads the appearances from the file, whichever squad is loaded', () => {
    const scene = new THREE.Group();
    for (const n of ['pelvis', 'v10_body', 'v2_body', 'v2_jersey_lod1', 'v0_body']) {
      const o = n === 'pelvis' ? new THREE.Object3D() : new THREE.Mesh();
      o.name = n;
      scene.add(o);
    }
    expect(variantPrefixes(scene)).toEqual(['v0_', 'v2_', 'v10_']);
  });

  it('gives every appearance in the shipped file a body, so nobody is invisible', async () => {
    const { scene } = await loadStadiumGeometry('public/assets/afl_player.glb');
    const prefixes = variantPrefixes(scene);
    expect(prefixes).toEqual(['v0_', 'v1_', 'v2_', 'v3_', 'v4_', 'v5_', 'v6_', 'v7_', 'v8_', 'v9_']);
    for (const prefix of prefixes) {
      const meshes: string[] = [];
      scene.traverse((o) => { if ((o as THREE.Mesh).isMesh && o.name.startsWith(prefix)) meshes.push(o.name); });
      expect(meshes).toHaveLength(15);
    }
  }, 60_000);

  it('varies height a little and never changes it for the same player', () => {
    for (let id = 0; id < 130; id++) {
      expect(playerStature(id)).toBeGreaterThan(0.97);
      expect(playerStature(id)).toBeLessThan(1.04);
      expect(playerStature(id)).toBe(playerStature(id));
    }
  });
});
