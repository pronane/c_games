import { describe, expect, it } from 'vitest';
import fs from 'node:fs';
import path from 'node:path';
import BALL_RENDER from '../src/render/ballRender.json';

/**
 * The drawn ball's size and colour have one home (#694).
 *
 * `shared/sports_capture/ball_assets.py` measures the shipped GLB against the
 * simulated oval using `ballRender.json`. If the game went back to hardcoding 0.19
 * or its own yellow, the contract would keep passing while the screen showed
 * something else — so the literals are checked out of the sources here.
 */
describe('ball render data', () => {
  const src = (file: string) => fs.readFileSync(path.join(__dirname, '..', 'src', file), 'utf8');

  it('pins the numbers the asset contract measures', () => {
    expect(BALL_RENDER.scale).toBe(0.19);
    expect(BALL_RENDER.leatherColor).toBe('#f1ce32');
  });

  it('is the only place the scale and the sherrin colour are written', () => {
    expect(src('main.ts')).toContain('BALL_RENDER.scale');
    expect(src('render/ballReadability.ts')).toContain('BALL_RENDER.leatherColor');
    expect(src('render/ballReadability.ts')).toContain('BALL_RENDER.scale');
    for (const file of ['main.ts', 'render/ballReadability.ts']) {
      expect(src(file)).not.toMatch(/setScalar\(0\.19/);
      expect(src(file)).not.toContain("'#f1ce32'");
    }
  });
});
