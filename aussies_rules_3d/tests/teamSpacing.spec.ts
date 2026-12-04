import { describe, expect, it } from 'vitest';
import { AFL_SETTINGS } from '../src/rules/types';
import { MatchSim } from '../src/sim/match';
import { captureIntent } from '../src/sim/captureScenario';
import { measureSpacing } from '../src/sim/teamPlan';

describe('AI spacing & anti-swarming telemetry (#693 / #698)', () => {
  it('measures deterministic player spacing and nearest-neighbour metrics over a 30s match passage', () => {
    const sim = new MatchSim({ ...AFL_SETTINGS, seed: 42, quarterSeconds: 120 }, 'afl', 0);
    sim.start();
    let maxWithin5m = 0;
    let sumWithin5m = 0;
    let sumNearest = 0;
    let samples = 0;
    let minSpread = Infinity;

    for (let tick = 0; tick < 1800; tick++) {
      sim.update(1 / 60, captureIntent(tick));
      if (tick % 30 === 0 && sim.state.phase === 'live') {
        const s = measureSpacing(sim.state);
        maxWithin5m = Math.max(maxWithin5m, s.playersWithin5mOfBall);
        sumWithin5m += s.playersWithin5mOfBall;
        sumNearest += s.meanNearestNeighbourMetres;
        minSpread = Math.min(minSpread, s.teamLongitudinalSpreadMetres[0], s.teamLongitudinalSpreadMetres[1]);
        samples++;
      }
    }

    expect(samples).toBeGreaterThan(20);
    const meanWithin5m = sumWithin5m / samples;
    const meanNearest = sumNearest / samples;
    expect(meanWithin5m).toBeLessThan(8);
    expect(maxWithin5m).toBeLessThan(14);
    expect(meanNearest).toBeGreaterThan(4);
    expect(minSpread).toBeGreaterThan(20);
  });
});
