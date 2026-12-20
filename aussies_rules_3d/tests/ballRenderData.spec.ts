import { describe, expect, it } from 'vitest';
import fs from 'node:fs';
import path from 'node:path';
import BALL_RENDER from '../src/render/ballRender.json';

/**
 * The drawn ball's size and colour have one home (#694).
 *
 * `shared/sports_capture/ball_assets.py` measures the shipped GLB against the
 * simulated oval using `ballRender.json`. The mesh is already the 280 mm profile,
 * so the scale is 1. Day leather is red; dusk uses the yellow night ball. The
 * literals live in the JSON, not in the renderer.
 */
describe('ball render data', () => {
  const src = (file: string) => fs.readFileSync(path.join(__dirname, '..', 'src', file), 'utf8');

  it('pins the numbers the asset contract measures', () => {
    expect(BALL_RENDER.scale).toBe(1);
    expect(BALL_RENDER.leatherColor).toBe('#A32018');
    expect(BALL_RENDER.nightLeatherColor).toBe('#F1CE32');
  });

  it('is the only place the scale and the sherrin colours are written', () => {
    expect(src('main.ts')).toContain('BALL_RENDER.scale');
    expect(src('render/ballReadability.ts')).toContain('BALL_RENDER.leatherColor');
    expect(src('render/ballReadability.ts')).toContain('BALL_RENDER.nightLeatherColor');
    expect(src('render/ballReadability.ts')).toContain('BALL_RENDER.scale');
    for (const file of ['main.ts', 'render/ballReadability.ts']) {
      expect(src(file)).not.toMatch(/setScalar\(0\.19/);
      expect(src(file)).not.toContain("'#f1ce32'");
      expect(src(file)).not.toContain("'#F1CE32'");
      expect(src(file)).not.toContain("'#A32018'");
    }
  });
});
