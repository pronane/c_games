import { expect, it } from 'vitest';
import { summarizeTiming } from '../src/render/liveTiming';

const sample = (value: number) => ({ update: value, pose: value, renderSubmit: value, frameWork: value, rafInterval: value });
it('uses median and nearest-rank p95 without mutating the samples', () => {
  const rows = Array.from({ length: 20 }, (_, i) => sample(20 - i));
  expect(summarizeTiming(rows, 20).update).toEqual({ median: 10.5, p95: 19 });
  expect(rows[0].update).toBe(20);
});
it('rejects missing, non-finite or negative timing evidence', () => {
  expect(() => summarizeTiming([], 1)).toThrow('count');
  expect(() => summarizeTiming([{ ...sample(1), pose: NaN }], 1)).toThrow('pose');
  expect(() => summarizeTiming([sample(-1)], 1)).toThrow('update');
});
