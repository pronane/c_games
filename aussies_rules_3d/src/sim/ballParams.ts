/**
 * The shared parameter file format, in TypeScript (#781 S5).
 *
 * `shared/sports_core/params/*.txt` is the data both games read. The C loader is
 * `sports_ball_params_parse()` in `ball_physics.c`; this is the second loader,
 * and it is deliberately a mirror of it rather than a friendlier variant:
 *
 *   - `key = value`, one per line, `#` starts a comment anywhere on the line;
 *   - an unknown key is an error, never a silently ignored line, because a typo
 *     that leaves a default in place is exactly the bug a data file is supposed
 *     to make impossible;
 *   - a non-numeric or non-finite value is an error;
 *   - text that is neither a comment nor a `key = value` line is an error;
 *   - the parameters are only written when the whole file parses.
 *
 * The game does not hold its own copy of the numbers: `sharedBall.ts` reads
 * `params/ball_aussie.txt` through Vite's `?raw` import and parses it with this,
 * so the C and TypeScript models are looking at the same file. If the two
 * loaders ever disagree, the C test (`ball_physics_tests --params`) and the
 * vitest spec fail on the same commit.
 */
import ballAussieText from '../../../shared/sports_core/params/ball_aussie.txt?raw';
import ballAussieOvalText from '../../../shared/sports_core/params/ball_aussie_oval.txt?raw';

/** Exactly the keys `ball_params_apply_key()` accepts, in header order. */
export const BALL_PARAM_KEYS = [
  'gravity',
  'radius',
  'drag_linear',
  'drag_quadratic',
  'magnus',
  'magnus_altitude_min',
  'magnus_speed_gain',
  'spin_decay',
  'roll_drag',
  'restitution_grass',
  'restitution_hard',
  'friction_grass',
  'friction_hard',
  'spin_bounce',
  'bounce_variation',
  'min_bounce_speed',
  // #694: the oval. Absent from ball_aussie.txt, which is a sphere, so the base
  // below decides their value there; ball_aussie_oval.txt sets all three.
  'axis_ratio',
  'tumble_rate',
  'point_bounce',
] as const;

export type BallParamKey = (typeof BALL_PARAM_KEYS)[number];
export type BallParamValues = Record<BallParamKey, number>;

export class BallParamError extends Error {}

/** Parses a parameter file. Throws `BallParamError` rather than returning a
 *  half-applied set: a file that is wrong is wrong as a whole. `base` lets a
 *  caller layer one file over another, exactly as the C version parses into an
 *  existing struct. */
export function parseSportsBallParams(text: string, base: BallParamValues): BallParamValues {
  const values: BallParamValues = { ...base };
  const seen = new Set<BallParamKey>();
  const lines = text.split('\n');

  lines.forEach((rawLine, index) => {
    const hash = rawLine.indexOf('#');
    const line = (hash >= 0 ? rawLine.slice(0, hash) : rawLine).trim();
    if (line.length === 0) return;

    const eq = line.indexOf('=');
    if (eq < 0) {
      throw new BallParamError(`line ${index + 1}: "${line}" is not a key = value pair`);
    }
    const key = line.slice(0, eq).trim();
    const raw = line.slice(eq + 1).trim();
    if (key.length === 0) {
      throw new BallParamError(`line ${index + 1}: value with no key`);
    }
    if (!(BALL_PARAM_KEYS as readonly string[]).includes(key)) {
      throw new BallParamError(`line ${index + 1}: unknown key "${key}"`);
    }
    if (raw.length === 0) {
      throw new BallParamError(`line ${index + 1}: "${key}" has no value`);
    }
    const value = Number(raw);
    if (raw === '' || !Number.isFinite(value)) {
      throw new BallParamError(`line ${index + 1}: "${key} = ${raw}" is not a finite number`);
    }
    values[key as BallParamKey] = value;
    seen.add(key as BallParamKey);
  });

  return values;
}

/** The Aussie ball, as shipped. Nothing in the game should enter these numbers
 *  by hand; a change to how the oval behaves is a change to the .txt file. */
export const AUSSIE_BALL_FILE: BallParamValues = parseSportsBallParams(ballAussieText, {
  gravity: 9.81,
  radius: 0.15,
  drag_linear: 0.06,
  drag_quadratic: 0,
  magnus: 1.4,
  magnus_altitude_min: 0,
  magnus_speed_gain: 0,
  spin_decay: 0.35,
  roll_drag: 1.4,
  restitution_grass: 0.52,
  restitution_hard: 0.62,
  friction_grass: 0.8,
  friction_hard: 0.86,
  spin_bounce: 0.6,
  bounce_variation: 0.15,
  min_bounce_speed: 0.6,
  axis_ratio: 1,
  tumble_rate: 0,
  point_bounce: 0,
});

export const BALL_AUSSIE_TEXT = ballAussieText;

/**
 * The oval with its real measurements (#694), read from
 * `shared/sports_core/params/ball_aussie_oval.txt`.
 *
 * Not the ball the game plays with - `AUSSIE_BALL_PARAMS` above still is - but
 * it is the profile the oval cases in the recorded vectors are flown on, and the
 * dimensions the renderer should draw: 280 mm long, 175 mm wide.
 */
export const AUSSIE_OVAL_BALL_FILE: BallParamValues =
  parseSportsBallParams(ballAussieOvalText, AUSSIE_BALL_FILE);

export const BALL_AUSSIE_OVAL_TEXT = ballAussieOvalText;
