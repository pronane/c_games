import { expect, it } from 'vitest';
import { AFL_SETTINGS } from '../src/rules/types';
import { BroadcastDirector } from '../src/render/broadcastDirector';
import { MatchSim, emptyHumanIntent } from '../src/sim/match';

it('goes back to the normal camera as soon as a set shot has been taken', () => {
  let shots = 0;
  let stuck = 0;
  for (const seed of [2, 3]) {
    const sim = new MatchSim({ ...AFL_SETTINGS, seed }, 'afl', 0);
    sim.attract = true;
    sim.start();
    const director = new BroadcastDirector();
    let lingering = 0;
    let was = false;
    for (let t = 0; t < 18000; t++) {
      const events = sim.update(1 / 60, emptyHumanIntent());
      director.update(1 / 60, events, sim.state, { homeName: 'Home', awayName: 'Away' });
      const lining = sim.state.phase === 'freeKick' && !!sim.state.freeKick?.isSetShot;
      if (lining) {
        expect(director.recommendedMode).not.toBe('broadcast');
        if (!was) shots++;
      }
      was = lining;
      lingering = sim.state.phase === 'live' && director.recommendedMode === 'setShot' ? lingering + 1 : 0;
      stuck = Math.max(stuck, lingering);
    }
  }
  expect(shots).toBeGreaterThan(3);
  expect(stuck / 60).toBeLessThan(3); // it used to stay for up to 41 seconds of open play
}, 60_000);
