import { it, expect } from 'vitest';
import { PerspectiveCamera } from 'three';
import { MatchSim, emptyHumanIntent } from '../src/sim/match';
import { AFL_SETTINGS } from '../src/rules/types';
import { setupAerialFixture } from '../src/sim/aerialFixture';
import { BroadcastCamera } from '../src/render/camera';
for(const seed of [42,0x5eed5eed])
for(const fixture of ['boundary-kick','boundary-throw-in'] as const)
for(const aspect of [16/9,4/3])
it(`retains moving boundary context: ${fixture},seed=${seed},aspect=${aspect}`,()=>{
  const sim=new MatchSim({...AFL_SETTINGS,seed});sim.start();setupAerialFixture(sim,fixture);
  const camera=new PerspectiveCamera(46,aspect,0.5,1600),rig=new BroadcastCamera(camera);
  for(let tick=1;tick<=360;tick++){
    sim.update(1/60,emptyHumanIntent());const cp=sim.controlled();
    rig.update(1/60,sim.state,cp?{x:cp.x,y:1+(cp.y??0),z:cp.z}:null);
    if(tick%2)continue;
    expect(rig.diagnostics.landingVisible,`landing tick=${tick}`).toBe(true);
    expect(rig.diagnostics.contextVisible,`context tick=${tick}`).toBe(rig.diagnostics.contextPlayers);
    expect(camera.position.z).toBeGreaterThanOrEqual(81);
    expect(camera.projectionMatrix.elements.every(Number.isFinite)).toBe(true);
  }
});
