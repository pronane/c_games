import { it, expect } from 'vitest';
import { createRequire } from 'node:module';
const require = createRequire(import.meta.url);
const { captureBudget, deadlineReason } = require('../tools/capture_budget.cjs');
it('retains legacy deadline unless explicitly budgeting a longer recording', () => {
  expect(captureBudget().total).toBe(220000);
  expect(captureBudget(840000, 60000).total).toBe(840000);
});
it('allows progressing recordings beyond the old 220-second limit', () => {
  expect(deadlineReason(222000, 0, 220000, captureBudget(840000))).toBeNull();
});
it('fails bounded total and independent stalls', () => {
  expect(deadlineReason(840000, 0, 839000, captureBudget(840000))).toBe('CAPTURE_TOTAL_TIMEOUT');
  expect(deadlineReason(70000, 0, 10000, captureBudget(840000))).toBe('CAPTURE_STALLED');
});
it('rejects invalid and unbounded budgets', () => {
  for (const args of [[Infinity, 60000], [840001, 60000], [50000, 60000], [220000, 0]]) {
    expect(() => captureBudget(...args)).toThrow();
  }
});
