import { expect, it } from 'vitest';
import { measureMatch } from '../tools/match_stats';

// #1051 acceptance: 73 of 136 throw-ins repeated on the spot before the fix.
it('no throw-in is an instant repeat over 10 seeds of 5 minutes', () => {
  let throwIns = 0;
  for (let seed = 1; seed <= 10; seed++) {
    const m = measureMatch(seed, 300);
    expect(m.instantRepeats, `seed ${seed}`).toBe(0);
    throwIns += m.throwIns;
  }
  // the zero has to come from real throw-ins, not from there being none
  expect(throwIns).toBeGreaterThan(0);
}, 120_000);
