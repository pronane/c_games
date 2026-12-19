import { describe, expect, it } from 'vitest';
import { AFL_SETTINGS } from '../src/rules/types';
import { emptyHumanIntent, MatchSim } from '../src/sim/match';

describe('#1007 tactical observation isolation', () => {
  it('does not let a mutating decision observer change authoritative state', () => {
    const settings = { ...AFL_SETTINGS, seed: 11, quarterSeconds: 180 };
    const baseline = new MatchSim(settings, 'afl', 0);
    const observed = new MatchSim(settings, 'afl', 0);
    baseline.attract = true;
    observed.attract = true;
    observed.decisionObserver = (_playerId, command) => {
      // Deliberately hostile observer: the callback must receive a snapshot.
      command.moveX = 1000000;
      command.moveZ = -1000000;
    };
    baseline.start();
    observed.start();
    for (let tick = 0; tick < 180; tick++) {
      baseline.update(1 / 60, emptyHumanIntent());
      observed.update(1 / 60, emptyHumanIntent());
      expect(JSON.stringify(observed.state)).toBe(JSON.stringify(baseline.state));
    }
  });
});
