/**
 * The parameter file is the source of truth for both loaders (#781 S5).
 *
 * `shared/sports_core/params/*.txt` is read by `sports_ball_params_parse()` in C
 * and by `parseSportsBallParams()` here. These tests hold three things down:
 *
 *   1. the TypeScript loader is as strict as the C one, because a typo that
 *      silently leaves a default in place is the failure mode data files are
 *      supposed to remove;
 *   2. the shipped Aussie file, parsed here, is exactly the model the game runs;
 *   3. every shipped file parses, so adding one cannot break the other game.
 */
import { readFileSync, readdirSync } from 'node:fs';
import { describe, expect, it } from 'vitest';
import {
  AUSSIE_BALL_FILE,
  BALL_AUSSIE_OVAL_TEXT,
  BALL_AUSSIE_TEXT,
  BALL_PARAM_KEYS,
  BallParamError,
  parseSportsBallParams,
} from '../src/sim/ballParams';
import { AUSSIE_BALL_PARAMS } from '../src/sim/sharedBall';

const PARAMS_DIR = new URL('../../shared/sports_core/params/', import.meta.url);

const EMPTY = Object.fromEntries(BALL_PARAM_KEYS.map((key) => [key, 0])) as typeof AUSSIE_BALL_FILE;

describe('shared ball parameter files (#781 S5)', () => {
  it('reads 19 keys from the shipped file and nothing else', () => {
    expect(BALL_PARAM_KEYS).toHaveLength(19);
    const values = parseSportsBallParams(BALL_AUSSIE_TEXT, EMPTY);
    const nonZero = Object.entries(values).filter(([, v]) => v !== 0).map(([k]) => k).sort();
    expect(nonZero).toEqual(
      ['bounce_variation', 'drag_linear', 'friction_grass', 'friction_hard', 'gravity', 'magnus',
        'min_bounce_speed', 'radius', 'restitution_grass', 'restitution_hard', 'roll_drag',
        'spin_bounce', 'spin_decay'].sort(),
    );
  });

  it('is what the model actually runs', () => {
    // The one place the file and the model meet. If someone edits ball_aussie.txt
    // and forgets the model, or edits the model and forgets the file, this fails.
    const f = Math.fround;
    expect(AUSSIE_BALL_PARAMS.gravity).toBe(f(AUSSIE_BALL_FILE.gravity));
    expect(AUSSIE_BALL_PARAMS.radius).toBe(f(AUSSIE_BALL_FILE.radius));
    expect(AUSSIE_BALL_PARAMS.dragLinear).toBe(f(AUSSIE_BALL_FILE.drag_linear));
    expect(AUSSIE_BALL_PARAMS.dragQuadratic).toBe(f(AUSSIE_BALL_FILE.drag_quadratic));
    expect(AUSSIE_BALL_PARAMS.magnus).toBe(f(AUSSIE_BALL_FILE.magnus));
    expect(AUSSIE_BALL_PARAMS.spinDecay).toBe(f(AUSSIE_BALL_FILE.spin_decay));
    expect(AUSSIE_BALL_PARAMS.rollDrag).toBe(f(AUSSIE_BALL_FILE.roll_drag));
    expect(AUSSIE_BALL_PARAMS.restitution).toEqual([
      f(AUSSIE_BALL_FILE.restitution_grass),
      f(AUSSIE_BALL_FILE.restitution_hard),
    ]);
    expect(AUSSIE_BALL_PARAMS.friction).toEqual([
      f(AUSSIE_BALL_FILE.friction_grass),
      f(AUSSIE_BALL_FILE.friction_hard),
    ]);
    expect(AUSSIE_BALL_PARAMS.spinBounce).toBe(f(AUSSIE_BALL_FILE.spin_bounce));
    expect(AUSSIE_BALL_PARAMS.bounceVariation).toBe(f(AUSSIE_BALL_FILE.bounce_variation));
    expect(AUSSIE_BALL_PARAMS.minBounceSpeed).toBe(f(AUSSIE_BALL_FILE.min_bounce_speed));
    // ... and the numbers are the ones the C constructor ships, not just each other.
    expect(AUSSIE_BALL_PARAMS.dragLinear).toBe(f(0.06));
    expect(AUSSIE_BALL_PARAMS.restitution[0]).toBe(f(0.52));
    expect(AUSSIE_BALL_PARAMS.rollDrag).toBe(f(1.4));
  });

  it('reads the oval profile as a layer over the shipped ball', () => {
    // #694: ball_aussie_oval.txt restates the dimensions and the two oval rules
    // and inherits everything else, which is what "a profile, not a second model"
    // has to mean if the two are ever to be compared.
    const oval = parseSportsBallParams(BALL_AUSSIE_OVAL_TEXT, AUSSIE_BALL_FILE);
    expect(oval.radius).toBeCloseTo(0.0875, 10);
    expect(oval.axis_ratio).toBeCloseTo(1.6, 10);
    expect(oval.tumble_rate).toBeCloseTo(1.4, 10);
    expect(oval.point_bounce).toBeCloseTo(0.3, 10);
    expect(oval.gravity).toBe(AUSSIE_BALL_FILE.gravity);
    expect(oval.restitution_grass).toBe(AUSSIE_BALL_FILE.restitution_grass);
    expect(oval.friction_hard).toBe(AUSSIE_BALL_FILE.friction_hard);
    // ... and the shipped ball is still a sphere: the file that the game plays
    // with names none of the three keys.
    const shipped = parseSportsBallParams(BALL_AUSSIE_TEXT, EMPTY);
    expect(shipped.axis_ratio).toBe(0);
    expect(shipped.tumble_rate).toBe(0);
    expect(shipped.point_bounce).toBe(0);
  });

  it('accepts every parameter file the C ships', () => {
    const files = readdirSync(PARAMS_DIR).filter((name) => name.startsWith('ball_') && name.endsWith('.txt'));
    expect(files.length).toBeGreaterThanOrEqual(6);
    for (const name of files) {
      const text = readFileSync(new URL(name, PARAMS_DIR), 'utf8');
      expect(() => parseSportsBallParams(text, EMPTY), name).not.toThrow();
    }
  });

  it('refuses a typo instead of leaving a default in place', () => {
    expect(() => parseSportsBallParams('[shoulder]\n', EMPTY)).toThrow(BallParamError);
    expect(() => parseSportsBallParams('drag_linearr = 0.06\n', EMPTY)).toThrow(/unknown key/);
    expect(() => parseSportsBallParams('drag_linear\n', EMPTY)).toThrow(/not a key = value pair/);
    expect(() => parseSportsBallParams('drag_linear = \n', EMPTY)).toThrow(/has no value/);
    expect(() => parseSportsBallParams('drag_linear = fast\n', EMPTY)).toThrow(/not a finite number/);
    expect(() => parseSportsBallParams('drag_linear = 0.06 0.07\n', EMPTY)).toThrow(/not a finite number/);
    expect(() => parseSportsBallParams('= 0.06\n', EMPTY)).toThrow(/value with no key/);
    expect(() => parseSportsBallParams('drag_linear = NaN\n', EMPTY)).toThrow(/not a finite number/);
  });

  it('handles comments and blank lines the way the C does', () => {
    const values = parseSportsBallParams(
      '# a leading comment\n\n  gravity = 9.8   # trailing comment\n\t radius = 0.11 \n',
      EMPTY,
    );
    expect(values.gravity).toBe(9.8);
    expect(values.radius).toBe(0.11);
    expect(values.drag_linear).toBe(0);
  });

  it('does not half-apply a file that fails', () => {
    const base = parseSportsBallParams(BALL_AUSSIE_TEXT, EMPTY);
    const snapshot = { ...base };
    expect(() => parseSportsBallParams('gravity = 1\nnot a line\n', base)).toThrow();
    // `base` was not mutated: the caller's parameters are unchanged by a bad file.
    expect(base).toEqual(snapshot);
  });
});
