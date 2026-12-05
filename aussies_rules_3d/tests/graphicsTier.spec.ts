import { describe, it, expect } from 'vitest';
import {
  GRAPHICS_PROFILES,
  LOD_DISTANCES,
  pickLodLevel,
  pickLodQuality,
  resolveGraphicsProfile,
} from '../src/render/lod';

describe('Graphics tier profiles (#696)', () => {
  it('monotonically scales pixel ratio, shadows, and LOD distances across ultra/high/performance', () => {
    const ultra = resolveGraphicsProfile('ultra');
    const high = resolveGraphicsProfile('high');
    const perf = resolveGraphicsProfile('performance');

    expect(ultra.pixelRatioCap).toBeGreaterThan(high.pixelRatioCap);
    expect(high.pixelRatioCap).toBeGreaterThan(perf.pixelRatioCap);
    expect(ultra.shadows).toBe(true);
    expect(high.shadows).toBe(true);
    expect(perf.shadows).toBe(false);
    expect(ultra.lodDistances[0]).toBeGreaterThan(high.lodDistances[0]);
    expect(high.lodDistances[0]).toBeGreaterThan(perf.lodDistances[0]);
    expect(pickLodQuality('unknown')).toBe('high');
    expect(GRAPHICS_PROFILES.high.lodDistances).toEqual(LOD_DISTANCES.high);
    expect(pickLodLevel(12, perf.lodDistances)).toBe(1);
    expect(pickLodLevel(12, ultra.lodDistances)).toBe(0);
  });
});
