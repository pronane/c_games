export const TIMING_PHASES = ['update', 'pose', 'renderSubmit', 'frameWork', 'rafInterval'] as const;
export type TimingSample = Record<typeof TIMING_PHASES[number], number>;
export const TIMING_WARMUP = 60;
export const TIMING_FRAMES = 180;

export function summarizeTiming(samples: TimingSample[], expected = TIMING_FRAMES) {
  if (!Number.isInteger(expected) || expected < 1 || samples.length !== expected) {
    throw new Error('Unexpected timing sample count');
  }
  return Object.fromEntries(TIMING_PHASES.map(phase => {
    const values = samples.map(row => row?.[phase]);
    if (values.some(value => !Number.isFinite(value) || value < 0)) throw new Error(`Invalid ${phase} sample`);
    values.sort((a, b) => a - b);
    return [phase, {
      median: (values[Math.floor((expected - 1) / 2)] + values[Math.floor(expected / 2)]) / 2,
      p95: values[Math.ceil(expected * .95) - 1],
    }];
  }));
}
