import { beforeAll, it, expect } from 'vitest';
import { readFileSync } from 'node:fs';
import { PerspectiveCamera } from 'three';
import { GLTFLoader } from 'three/addons/loaders/GLTFLoader.js';
import { MatchSim, emptyHumanIntent } from '../src/sim/match';
import { AFL_SETTINGS } from '../src/rules/types';
import { setupAerialFixture } from '../src/sim/aerialFixture';
import { BroadcastCamera } from '../src/render/camera';
import { createCanopyCapture } from '../src/render/canopyCapture';
let measure:ReturnType<typeof createCanopyCapture>;
beforeAll(async()=>{const b=readFileSync('public/assets/stadium.glb');
  const g=await new GLTFLoader().parseAsync(b.buffer.slice(b.byteOffset,b.byteOffset+b.byteLength),'');measure=createCanopyCapture(g.scene);});
for(const seconds of [10,20])for(const aspect of [16/9,4/3])
it(`records real mesh coverage after ${seconds}s menu at ${aspect}`,()=>{
  const camera=new PerspectiveCamera(46,aspect,0.5,1600),rig=new BroadcastCamera(camera);
  const demo=new MatchSim({...AFL_SETTINGS,seed:0x5eed5eed});demo.attract=true;demo.start();
  for(let t=1;t<=seconds*60;t++){demo.update(1/60,emptyHumanIntent());rig.view=(['broadcast','aerial','wing'] as const)[Math.floor(t/540)%3];rig.update(1/60,demo.state);}
  const sim=new MatchSim({...AFL_SETTINGS,seed:0x5eed5eed});sim.start();setupAerialFixture(sim,'boundary-throw-in');rig.beginMatch();
  let peak=0,first=0;
  for(let t=1;t<=120;t++){
    sim.update(1/60,emptyHumanIntent());const cp=sim.controlled();rig.update(1/60,sim.state,cp?{x:cp.x,y:1+(cp.y??0),z:cp.z}:null);
    if(t%2)continue;
    expect(rig.diagnostics.landingVisible).toBe(true);expect(rig.diagnostics.contextVisible).toBe(rig.diagnostics.contextPlayers);
    const r=measure(camera,sim.state.ball,t);if(r.status!=='measured')throw new Error('missing measurement');
    peak=Math.max(peak,r.screenFraction);if(t===2)first=r.screenFraction;
  }
  console.log(JSON.stringify({seconds,aspect,first,peak}));
  // Narrow baseline non-regression budgets, NOT acceptable visual clutter.
  // A rejected aim-only reset exceeded the aerial 16:9 peak budget.
  const budget = seconds===10 ? (aspect===16/9 ? 0.315 : 0.32)
    : (aspect===16/9 ? 0.21 : 0.26);
  expect(peak).toBeLessThan(budget);
});
