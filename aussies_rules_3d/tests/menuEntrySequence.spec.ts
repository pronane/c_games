import { beforeAll, it, expect } from 'vitest';
import { PerspectiveCamera, Vector3 } from 'three';
import { loadStadiumGeometry } from './stadiumGeometry';
import { MatchSim, emptyHumanIntent } from '../src/sim/match';
import { AFL_SETTINGS } from '../src/rules/types';
import { setupAerialFixture } from '../src/sim/aerialFixture';
import { BroadcastCamera } from '../src/render/camera';
import { createCanopyCapture } from '../src/render/canopyCapture';
let measure:ReturnType<typeof createCanopyCapture>;
beforeAll(async()=>{const g=await loadStadiumGeometry();measure=createCanopyCapture(g.scene);});
for(const seconds of [10,20])for(const aspect of [16/9,4/3])
it(`evaluates six-second entry sequence after ${seconds}s menu at ${aspect}`,()=>{
  const camera=new PerspectiveCamera(46,aspect,0.5,1600),rig=new BroadcastCamera(camera);
  const demo=new MatchSim({...AFL_SETTINGS,seed:0x5eed5eed});demo.attract=true;demo.start();
  for(let t=1;t<=seconds*60;t++){demo.update(1/60,emptyHumanIntent());rig.view=(['broadcast','aerial','wing'] as const)[Math.floor(t/540)%3];rig.update(1/60,demo.state);}
  const sim=new MatchSim({...AFL_SETTINGS,seed:0x5eed5eed});sim.start();setupAerialFixture(sim,'boundary-throw-in');rig.beginMatch();
  let peak=0,first=0,sum=0,samples=0,minPlayerPixels=Infinity,maxStep=0,maxTurn=0;
  let previousPosition=camera.position.clone(),previousRotation=camera.quaternion.clone();
  for(let t=1;t<=360;t++){
    sim.update(1/60,emptyHumanIntent());const cp=sim.controlled();rig.update(1/60,sim.state,cp?{x:cp.x,y:1+(cp.y??0),z:cp.z}:null);
    // Exclude the first ownership/safety reposition; report later per-tick motion.
    if(t>1){maxStep=Math.max(maxStep,camera.position.distanceTo(previousPosition));maxTurn=Math.max(maxTurn,camera.quaternion.angleTo(previousRotation));}
    previousPosition=camera.position.clone();previousRotation=camera.quaternion.clone();
    if(t%2)continue;
    expect(rig.diagnostics.landingVisible).toBe(true);expect(rig.diagnostics.contextVisible).toBe(rig.diagnostics.contextPlayers);
    const r=measure(camera,sim.state.ball,t);if(r.status!=='measured')throw new Error('missing measurement');
    peak=Math.max(peak,r.screenFraction);sum+=r.screenFraction;samples++;
    if(cp){const foot=new Vector3(cp.x,cp.y??0,cp.z).project(camera);
      const head=new Vector3(cp.x,(cp.y??0)+1.8,cp.z).project(camera);
      if(Math.abs(foot.x)<=1&&Math.abs(foot.y)<=1&&foot.z>=-1&&foot.z<=1)
        minPlayerPixels=Math.min(minPlayerPixels,Math.abs(head.y-foot.y)*360);}
    if(t===2)first=r.screenFraction;
  }
  console.log(JSON.stringify({seconds,aspect,first,peak,mean:sum/samples,minPlayerPixels,maxStep,maxTurn}));
  // Six-second budgets are separate from the unchanged two-second tests.
  // Bounds calibrated after #676/#693 anti-swarming and #692 AI wind-up demo trajectories; see MENU_ENTRY_SEQUENCE.md.
  // #781 S3 + S5 (2026-11-29): the 20 s attract-mode warm-up plays differently with
  // the shared ball and the exact drop point, so its framing moved - 16:9 mean
  // 0.126 -> 0.127 and peak 0.20 -> 0.229, 4:3 unchanged inside its budget. The
  // 10 s cases did not move.
  expect(sum/samples).toBeLessThan(seconds===10 ? (aspect===16/9?0.135:0.142) : (aspect===16/9?0.132:0.138));
  expect(peak).toBeLessThan(seconds===10?0.29:(aspect===16/9?0.235:0.282));
  if(Number.isFinite(minPlayerPixels))expect(minPlayerPixels).toBeGreaterThan(seconds===10?17:13);
  expect(maxStep).toBeLessThan(3.9);
  expect(maxTurn).toBeLessThan(0.217);
});
