import { it, expect } from 'vitest';
import { PerspectiveCamera, Vector3 } from 'three';
import { MatchSim } from '../src/sim/match';
import { AFL_SETTINGS } from '../src/rules/types';
import { PRESSURE_FIXTURES, setupPressureFixture, pressureIntent } from '../src/sim/captureScenario';
import { BroadcastCamera } from '../src/render/camera';
import { contestContext } from '../src/render/contestContext';
import { FRAMED_CONTEST_RADIUS, PLAY_DROP_DISTANCE } from '../src/render/spectatorCamera';

for (const seed of [42, 0x5eed5eed])
for (const fixture of PRESSURE_FIXTURES) it(`moving composition: ${fixture}, seed=${seed}`, () => {
  const sim = new MatchSim({ ...AFL_SETTINGS, seed }); sim.start();
  setupPressureFixture(sim, fixture);
  const camera = new PerspectiveCamera(46, 16 / 9, 0.5, 1600);
  const rig = new BroadcastCamera(camera);
  const seen = (x: number, y: number, z: number) => {
    const v = new Vector3(x, y, z).project(camera);
    return Math.abs(v.x) <= 0.95 && Math.abs(v.y) <= 0.95 && v.z < 1;
  };
  let context = 0, landing = 0, ball = 0, near = 0;
  const heights: number[] = [];
  for (let tick = 0; tick < 360; tick++) {
    sim.update(1 / 60, pressureIntent(fixture, tick));
    const cp = sim.controlled();
    rig.update(1 / 60, sim.state, cp ? { x: cp.x, y: 1 + (cp.y ?? 0), z: cp.z } : null);
    if (tick % 2 !== 1) continue;
    const b = sim.state.ball;
    ball += Number(!seen(b.x, b.y, b.z));
    heights.push(1.85 / (2 * camera.position.distanceTo(new Vector3(b.x, 1, b.z)) * Math.tan(camera.fov * Math.PI / 360)));
    // On a long kick the picture follows the ball. The landing spot and the men under it belong in it
    // once the ball is on its way down to them; holding them from the boot made everyone a speck.
    const { anchor, players } = contestContext(sim.state);
    if (Math.hypot(b.x - anchor.x, b.z - anchor.z) <= PLAY_DROP_DISTANCE - 4) {
      near++;
      landing += Number(!seen(anchor.x, 0.15, anchor.z));
      context += Number(players.some((p) => Math.hypot(p.x - anchor.x, p.z - anchor.z) <= FRAMED_CONTEST_RADIUS && !seen(p.x, 1, p.z)));
    }
    // All sampled poses must remain finite, including emergency corrections.
    expect([...camera.position.toArray(), camera.fov].every(Number.isFinite)).toBe(true);
  }
  expect(near).toBeGreaterThan(90);
  expect(ball).toBe(0);
  expect(heights.sort((x, y) => x - y)[Math.floor(heights.length / 10)]).toBeGreaterThan(0.035);
  expect(context).toBe(0);
  expect(landing).toBe(0);
});
