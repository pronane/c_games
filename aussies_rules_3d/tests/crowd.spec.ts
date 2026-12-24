import { describe, expect, it } from 'vitest';
import { FIELD } from '../src/rules/types';
import { isOutOfBounds } from '../src/rules/field';
import { CROWD_TIERS, CROWD_UP, buildCrowdGeometry, crowdClothes, crowdOnItsFeet } from '../src/render/crowd';

describe('crowd', () => {
  const geo = buildCrowdGeometry();
  const pos = geo.getAttribute('position');

  it('seats a row of people on every row of both tiers, under the roof', () => {
    const rows = CROWD_TIERS.reduce((n, t) => n + t.rows, 0);
    expect(rows).toBe(48);
    geo.computeBoundingBox();
    expect(geo.boundingBox!.min.y).toBeCloseTo(1.6, 5);
    expect(geo.boundingBox!.max.y).toBeLessThan(32.2);
    // stadium.glb: the upper tier ends 51.6 m past the boundary
    expect(geo.boundingBox!.max.x).toBeLessThan(FIELD.boundaryA + 51.6);
  });

  it('keeps everyone off the ground', () => {
    for (let i = 0; i < pos.count; i++) expect(isOutOfBounds(pos.getX(i), pos.getZ(i), 8)).toBe(true);
  });

  it('is visible from the field and from behind', () => {
    const index = geo.getIndex()!;
    let inward = 0;
    for (let f = 0; f < index.count; f += 3) {
      const [a, b, c] = [0, 1, 2].map(k => index.getX(f + k));
      const ux = pos.getX(b) - pos.getX(a), uy = pos.getY(b) - pos.getY(a), uz = pos.getZ(b) - pos.getZ(a);
      const vx = pos.getX(c) - pos.getX(a), vy = pos.getY(c) - pos.getY(a), vz = pos.getZ(c) - pos.getZ(a);
      const nx = uy * vz - uz * vy, nz = ux * vy - uy * vx;
      if (nx * pos.getX(a) + nz * pos.getZ(a) < 0) inward++;
    }
    expect(inward).toBe(index.count / 6);
  });

  it('stays cheap: one mesh, under 40,000 triangles', () => {
    expect(geo.getIndex()!.count / 3).toBeLessThan(40_000);
  });
});

describe('what the crowd does', () => {
  it('a few people are always up, more as play nears goal, and most of them after one', () => {
    expect(crowdOnItsFeet(0, 0)).toBeCloseTo(CROWD_UP.quiet, 5);
    expect(crowdOnItsFeet(0, 1)).toBeCloseTo(CROWD_UP.nearGoal, 5);
    expect(crowdOnItsFeet(1, 0.5)).toBeCloseTo(CROWD_UP.goal, 5);
    let last = 1;
    for (let c = 1; c >= 0; c -= 0.05) { // it dies down without a jump
      const now = crowdOnItsFeet(c, 0.3);
      expect(now).toBeLessThanOrEqual(last);
      expect(last - now).toBeLessThan(0.3);
      last = now;
    }
  });

  it('wears both clubs\' colours, the home side\'s most', () => {
    const worn = crowdClothes(['#aa0001'], ['#0000aa']);
    const n = (c: string) => worn.filter((x) => x === c).length;
    expect(n('#aa0001')).toBeGreaterThan(n('#0000aa'));
    expect(n('#0000aa')).toBeGreaterThan(0);
    expect(worn.length).toBeGreaterThan((n('#aa0001') + n('#0000aa')) * 3); // and mostly its own clothes
  });
});
