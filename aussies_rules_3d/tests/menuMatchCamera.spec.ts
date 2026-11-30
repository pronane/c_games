import { it, expect } from 'vitest';
import { PerspectiveCamera } from 'three';
import { MatchSim, emptyHumanIntent } from '../src/sim/match';
import { AFL_SETTINGS } from '../src/rules/types';
import { AERIAL_FIXTURES, setupAerialFixture } from '../src/sim/aerialFixture';
import { BroadcastCamera } from '../src/render/camera';
for(const seconds of [1,10,20])
for(const fixture of AERIAL_FIXTURES)
for(const aspect of [16/9,4/3])
it(`hands menu ${seconds}s to ${fixture}/${aspect}`,()=>{
  const camera=new PerspectiveCamera(46,aspect,0.5,1600),rig=new BroadcastCamera(camera);
  const demo=new MatchSim({...AFL_SETTINGS,seed:0x5eed5eed});demo.attract=true;demo.start();
  for(let tick=1;tick<=seconds*60;tick++){
    demo.update(1/60,emptyHumanIntent());
    rig.view=(['broadcast','aerial','wing'] as const)[Math.floor(tick/540)%3];rig.update(1/60,demo.state);
  }
  const pose=camera.position.toArray();
  const sim=new MatchSim({...AFL_SETTINGS,seed:0x5eed5eed});sim.start();setupAerialFixture(sim,fixture);
  const before=JSON.stringify(sim.state);rig.beginMatch();
  expect(rig.view).toBe('broadcast');expect(camera.position.toArray()).toEqual(pose);
  expect(JSON.stringify(sim.state)).toBe(before);
  for(let tick=1;tick<=120;tick++){
    sim.update(1/60,emptyHumanIntent());const cp=sim.controlled();
    rig.update(1/60,sim.state,cp?{x:cp.x,y:1+(cp.y??0),z:cp.z}:null);
    if(tick%2)continue;
    expect(rig.diagnostics.contextVisible).toBe(rig.diagnostics.contextPlayers);
    expect(rig.diagnostics.landingVisible).toBe(true);
    expect(camera.position.z).toBeGreaterThanOrEqual(81);
    expect(camera.projectionMatrix.elements.every(Number.isFinite)).toBe(true);
  }
});
