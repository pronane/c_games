import { it, expect } from 'vitest';
import { createRequire } from 'node:module';
const require = createRequire(import.meta.url);
const { captureBudget, deadlineReason } = require('../tools/capture_budget.cjs');
const { validateTimingReport } = require('../tools/live_timing_validation.cjs');
const budget = captureBudget(840000, 120000);
it('allows slow live RAF progress beyond five minutes, but rejects stalls and total overruns', () => {
  expect(deadlineReason(400000, 0, 399000, budget)).toBeNull();
  expect(deadlineReason(400000, 0, 280000, budget)).toBe('CAPTURE_STALLED');
  expect(deadlineReason(840000, 0, 839000, budget)).toBe('CAPTURE_TOTAL_TIMEOUT');
});
const report = () => ({ schema: 'afl-live-timing-v1', players: 36, warmup: 60, gpuMs: null,
  settings: { seed: 0x5eed5eed },
  samples: Array.from({length: 180}, () => ({update: 1, pose: 2, renderSubmit: 3, frameWork: 7, rafInterval: 8})),
  ms: Object.fromEntries(['update','pose','renderSubmit','frameWork','rafInterval'].map(k => [k, {median: 2, p95: 3}])) });
it('accepts complete timing evidence without reducing warmup or sample count', () => {
  expect(validateTimingReport(report()).samples).toHaveLength(180);
});
it('rejects partial, malformed, wrong-player and GPU-claim evidence', () => {
  const short = report(); short.samples.pop(); expect(() => validateTimingReport(short)).toThrow('Incomplete');
  const bad = report(); bad.samples[0].pose = NaN; expect(() => validateTimingReport(bad)).toThrow('pose');
  const missing = report(); delete missing.ms.update; expect(() => validateTimingReport(missing)).toThrow('update');
  expect(() => validateTimingReport({...report(), players: 35})).toThrow();
  expect(() => validateTimingReport({...report(), gpuMs: 1})).toThrow();
});
