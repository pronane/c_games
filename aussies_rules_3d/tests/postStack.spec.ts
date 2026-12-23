import * as THREE from 'three';
import { OutputPass } from 'three/addons/postprocessing/OutputPass.js';
import { describe, expect, it } from 'vitest';
import { BLOOM, createPostStack } from '../src/render/post';

// Passes only touch WebGL when they render, so a size-only renderer is enough here.
const renderer = {
  getPixelRatio: () => 1,
  getSize: (v: THREE.Vector2) => v.set(960, 540),
  domElement: { width: 960, height: 540 },
} as unknown as THREE.WebGLRenderer;

describe('post stack', () => {
  for (const tier of ['high', 'ultra'] as const) {
    it(`${tier} converts linear light for the screen after bloom`, () => {
      const post = createPostStack(renderer, new THREE.Scene(), new THREE.PerspectiveCamera(), tier)!;
      const passes = post.composer.passes;
      const output = passes.findIndex(p => p instanceof OutputPass);
      expect(output).toBeGreaterThan(passes.indexOf(post.bloom));
      expect(output).toBeLessThan(passes.indexOf(post.vignette));
    });
  }

  it('lets floodlights bloom but not sunlit paint or roofs', () => {
    // Linear light under the midday rig: paint about 1, dugout roofs about 2,
    // floodlight panels 6 (emissiveStrength in stadium.glb).
    expect(BLOOM.threshold).toBeGreaterThan(2.5);
    expect(BLOOM.threshold).toBeLessThan(5);
  });

  it('has no post stack on the performance tier', () => {
    expect(createPostStack(renderer, new THREE.Scene(), new THREE.PerspectiveCamera(), 'performance')).toBeNull();
  });
});
