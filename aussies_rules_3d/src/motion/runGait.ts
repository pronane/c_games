/**
 * Speed-driven running legs: a TypeScript port of `shared/arena_motion/run_gait.h` (#1045).
 *
 * A captured run cycle only fits the speed it was captured at. Here the leg timing comes from the
 * speed instead: steps per second, how long a foot stays down, how high the heel recovers. While a
 * foot is down it moves back exactly as fast as the body moves forward, so it does not slide.
 * Presentation only: nothing here feeds the simulation.
 *
 * Lengths are fractions of the leg (hip to ankle, straight). Phase 0..1 is one full cycle (two
 * steps); the left foot lands at 0, the right at 0.5.
 */
export interface GaitParams {
  /** Full cycles per second. */
  cadence: number;
  /** Share of the cycle each foot is on the ground. */
  duty: number;
  /** Landing and push-off distance from the hip. */
  ahead: number;
  behind: number;
  /** Mean hip height above the ankle's resting height, and its rise and fall each way. */
  hip: number;
  bob: number;
  /** 0 walk/jog .. 1 sprint. */
  drive: number;
  /** Forward trunk lean, radians. */
  lean: number;
}

export interface GaitFoot {
  /** Ankle ahead (+) or behind (-) of the hip. */
  along: number;
  /** Ankle above its resting height. */
  up: number;
  /** Toes down (+) / up (-), radians. */
  pitch: number;
  down: boolean;
}

type Keys = readonly (readonly [number, number])[];
const CADENCE: Keys = [[0.6, 0.75], [1.5, 1.05], [3, 1.3], [5, 1.5], [7, 1.76], [9, 2.1]];
/** Ground covered while one foot is down: what a leg can reach without a lunge. */
const TRAVEL: Keys = [[0.6, 0.6], [1.5, 0.84], [3, 0.86], [5, 0.87], [9, 0.88]];
const HIP: Keys = [[0.6, 0.965], [1.5, 0.922], [3, 0.905], [5, 0.895], [9, 0.89]];
const BOB: Keys = [[0.6, 0.008], [1.5, 0.018], [3, 0.036], [5, 0.036], [9, 0.026]];

function curve(key: Keys, x: number): number {
  if (x <= key[0][0]) return key[0][1];
  for (let i = 1; i < key.length; i++) {
    if (x <= key[i][0]) {
      const u = (x - key[i - 1][0]) / (key[i][0] - key[i - 1][0]);
      return key[i - 1][1] + (key[i][1] - key[i - 1][1]) * u;
    }
  }
  return key[key.length - 1][1];
}

export function gaitParams(speedIn: number, legIn: number): GaitParams {
  const speed = Math.max(0.3, speedIn);
  const leg = Math.max(0.05, legIn);
  const cadence = curve(CADENCE, speed);
  let ground = curve(TRAVEL, speed);
  let duty = (ground * leg * cadence) / speed;
  if (duty > 0.62) {
    duty = 0.62;
    ground = (speed * duty) / cadence / leg;
  }
  const drive = Math.min(1, Math.max(0, (speed - 1.8) / 5.7));
  return {
    cadence, duty, ahead: ground * 0.38, behind: ground * 0.62,
    hip: curve(HIP, speed), bob: curve(BOB, speed), drive, lean: 0.035 + 0.125 * drive,
  };
}

export function wrapPhase(phase: number): number {
  const p = phase - Math.floor(phase);
  return p >= 1 ? 0 : p;
}

/** Catmull-Rom on uneven knots with clamped ends. */
function spline(x: readonly number[], y: readonly number[], m0: number, m1: number, t: number): number {
  const n = x.length;
  if (t <= x[0]) return y[0];
  if (t >= x[n - 1]) return y[n - 1];
  let i = 1;
  while (i < n - 1 && t > x[i]) i++;
  const h = x[i] - x[i - 1];
  const u = (t - x[i - 1]) / h;
  const a = i === 1 ? m0 : (y[i] - y[i - 2]) / (x[i] - x[i - 2]);
  const b = i === n - 1 ? m1 : (y[i + 1] - y[i - 1]) / (x[i + 1] - x[i - 1]);
  const u2 = u * u;
  const u3 = u2 * u;
  return (2 * u3 - 3 * u2 + 1) * y[i - 1] + (u3 - 2 * u2 + u) * h * a
    + (-2 * u3 + 3 * u2) * y[i] + (u3 - u2) * h * b;
}

const SWING_T = [0, 0.2, 0.42, 0.62, 0.84, 1] as const;

/** Where one ankle is. `phaseIn` is that foot's own phase: 0 when it lands. */
export function gaitFoot(g: GaitParams, phaseIn: number): GaitFoot {
  const d = g.drive;
  const phase = wrapPhase(phaseIn);
  if (phase < g.duty) {
    const u = phase / g.duty;
    let roll = u > 0.55 ? (u - 0.55) / 0.45 : 0;
    roll = roll * roll * (3 - 2 * roll);
    return {
      along: g.ahead - (g.ahead + g.behind) * u,
      up: roll * 0.092,
      pitch: roll * (0.75 + 0.2 * d),
      down: true,
    };
  }
  const u = (phase - g.duty) / (1 - g.duty);
  const swing = ((1 - g.duty) / g.duty) * (g.ahead + g.behind);
  const z = [-g.behind, -g.behind - 0.05 - 0.1 * d, -0.24 - 0.1 * d, 0.09 + 0.05 * d, g.ahead + 0.06 + 0.07 * d, g.ahead];
  const y = [0.092, 0.21 + 0.2 * d, 0.2 + 0.4 * d, 0.14 + 0.31 * d, 0.055 + 0.1 * d, 0];
  const p = [0.75 + 0.2 * d, 0.85 + 0.35 * d, 0.6 + 0.5 * d, 0.15 + 0.15 * d, -0.18, -0.04];
  return {
    along: spline(SWING_T, z, -swing * 0.6, -swing * 0.75, u),
    up: Math.max(0, spline(SWING_T, y, 0.8, -0.25, u)),
    pitch: spline(SWING_T, p, 1, 0, u),
    down: false,
  };
}

/** Hip height above the ankles' resting height: lowest as the weight passes over each foot. */
export function gaitHip(g: GaitParams, phase: number): number {
  return g.hip - g.bob * Math.cos(4 * Math.PI * (phase - g.duty * 0.5));
}
