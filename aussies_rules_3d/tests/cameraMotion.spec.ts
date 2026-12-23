import { it, expect } from 'vitest';
import { PerspectiveCamera } from 'three';
import { MatchSim } from '../src/sim/match';
import { AFL_SETTINGS } from '../src/rules/types';
import { PRESSURE_FIXTURES, setupPressureFixture, pressureIntent } from '../src/sim/captureScenario';
import { BroadcastCamera } from '../src/render/camera';

for (const seed of [42, 0x5eed5eed])
for (const fixture of PRESSURE_FIXTURES) it(`moving composition: ${fixture}, seed=${seed}`, () => {
  const sim = new MatchSim({ ...AFL_SETTINGS, seed }); sim.start();
  setupPressureFixture(sim, fixture);
  const camera = new PerspectiveCamera(46, 16 / 9, 0.5, 1600);
  const rig = new BroadcastCamera(camera);
  let context = 0, landing = 0;
  for (let tick = 0; tick < 360; tick++) {
    sim.update(1 / 60, pressureIntent(fixture, tick));
    const cp = sim.controlled();
    rig.update(1 / 60, sim.state, cp ? { x: cp.x, y: 1 + (cp.y ?? 0), z: cp.z } : null);
    if (tick % 2 !== 1) continue;
    context += Number(rig.diagnostics.contextVisible < rig.diagnostics.contextPlayers);
    landing += Number(!rig.diagnostics.landingVisible);
    // All sampled poses must remain finite, including emergency corrections.
    expect([...camera.position.toArray(), camera.fov].every(Number.isFinite)).toBe(true);
  }
  expect(context).toBe(0);
  expect(landing).toBe(0);
});
