import { expect, it } from 'vitest';
import { AFL_SETTINGS } from '../src/rules/types';
import { PerspectiveCamera, Vector3 } from 'three';
import { BroadcastCamera } from '../src/render/camera';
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

it('keeps the kicker and the ball in the picture as he walks back and runs in', () => {
  let shots = 0;
  let worst = 0;
  for (const seed of [2, 3, 0x5eed5eed]) {
    const sim = new MatchSim({ ...AFL_SETTINGS, seed }, 'afl', 0);
    sim.attract = true;
    sim.start();
    const camera = new PerspectiveCamera(46, 16 / 9, 0.5, 1600);
    const rig = new BroadcastCamera(camera);
    rig.beginMatch();
    let was = false;
    for (let t = 0; t < 18000; t++) {
      sim.update(1 / 60, emptyHumanIntent());
      const s = sim.state;
      const lining = sim.shotOn && s.phase === 'freeKick' && !!s.freeKick?.isSetShot;
      rig.setMode(lining ? 'setShot' : 'broadcast');
      const at = s.players.find((p) => p.id === s.ball.holderId) ?? s.ball;
      rig.update(1 / 60, s, { x: at.x, y: 1, z: at.z });
      if (lining) {
        if (!was) shots++;
        const seen = new Vector3(s.ball.x, s.ball.y, s.ball.z).project(camera);
        worst = Math.max(worst, Math.abs(seen.x), Math.abs(seen.y));
      }
      was = lining;
    }
  }
  expect(shots).toBeGreaterThan(3);
  expect(worst).toBeLessThan(0.8); // he used to walk back out of the bottom of it
}, 60_000);
