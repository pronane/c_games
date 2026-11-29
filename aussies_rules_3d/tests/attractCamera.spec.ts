import { it, expect } from 'vitest';
import { PerspectiveCamera, Vector3 } from 'three';
import { MatchSim, emptyHumanIntent } from '../src/sim/match';
import { AFL_SETTINGS } from '../src/rules/types';
import { BroadcastCamera } from '../src/render/camera';
it('retains mathematical ball projection through attract view changes (not renderer sign-off)', () => {
  const sim = new MatchSim({ ...AFL_SETTINGS, seed: 0x5eed5eed, quarterSeconds: 300 });
  sim.attract = true; sim.start();
  const camera = new PerspectiveCamera(46, 16/9, 0.5, 1600);
  const rig = new BroadcastCamera(camera);
  let bad = 0, peak = 0;
  for(let frame=0; frame<1100; frame++) {
    for(let i=0;i<6;i++) sim.update(1/60, emptyHumanIntent());
    rig.view = (['broadcast','aerial','wing'] as const)[Math.floor((frame+1)*0.1/9)%3];
    rig.update(0.1, sim.state, null);
    const b = sim.state.ball;
    const p = new Vector3(b.x, Math.max(b.y,0.15), b.z).project(camera);
    peak=Math.max(peak,camera.position.length());
    if(!Number.isFinite(p.x)||Math.abs(p.x)>.78||Math.abs(p.y)>.78||Math.abs(p.z)>1){
      bad++;
    }
  }
  expect(bad).toBe(0); expect(peak).toBeLessThan(camera.far);
}, 20000);
