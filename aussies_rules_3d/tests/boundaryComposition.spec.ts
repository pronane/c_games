import { readFileSync } from 'node:fs';
import { it, expect } from 'vitest';
import { PerspectiveCamera, Vector3, Vector4 } from 'three';
import { projectedCoverage } from '../src/render/projectedCoverage';
import { MatchSim } from '../src/sim/match';
import { AFL_SETTINGS } from '../src/rules/types';
import { BroadcastCamera } from '../src/render/camera';
// Landmark-only regression: this does NOT measure canopy screen area or occlusion.
// PR573 rendered boundary samples retained a dominant roof despite passing this test.
// Derive the landmark from the shipped asset, not an assumed stadium layout.
const glb=readFileSync('public/assets/stadium.glb');
const model=JSON.parse(glb.subarray(20,20+glb.readUInt32LE(12)).toString());
const node=model.nodes.find((n: {name: string})=>n.name==='BenchCanopy.-1');
const primitive=model.meshes[node.mesh].primitives[0];
const bounds=model.accessors[primitive.attributes.POSITION];
const roofY=node.translation[1]+bounds.max[1],roofZ=node.translation[2]+bounds.min[2];
for(const x of [-10,0,10])
for(const aspect of [16/9,4/3])
it(`retains near-wing scale and local canopy-edge placement at x=${x}, aspect=${aspect} (geometry only)`,()=>{
  const sim=new MatchSim({...AFL_SETTINGS,seed:42});sim.start();sim.state.phase='live';
  for(const p of sim.state.players){p.x=p.team===0?-55:55;p.z=0;}
  const cp=sim.controlled()!;cp.x=x;cp.z=70;sim.engine.giveBallTo(cp.id);
  Object.assign(sim.state.ball,{x,y:1.05,z:70,vx:0,vy:0,vz:0});
  const camera=new PerspectiveCamera(46,aspect,0.5,1600),rig=new BroadcastCamera(camera);
  for(let i=0;i<360;i++)rig.update(1/60,sim.state,{x,y:1,z:70});
  const feet=new Vector3(x,0,70).project(camera),head=new Vector3(x,1.8,70).project(camera);
  // Track the top/front canopy landmark directly in front of the action.
  const canopy=new Vector3(x,roofY,roofZ).project(camera);
  // Read every indexed triangle from the actual canopy mesh. This node has
  // translation only; fail explicitly if asset authoring changes that contract.
  expect(node.rotation).toBeUndefined(); expect(node.scale).toBeUndefined();
  const binaryStart=20+glb.readUInt32LE(12)+8;
  const positions=model.accessors[primitive.attributes.POSITION];
  const indices=model.accessors[primitive.indices];
  expect(positions.componentType).toBe(5126);
  expect([5123,5125]).toContain(indices.componentType);
  const pv=model.bufferViews[positions.bufferView],iv=model.bufferViews[indices.bufferView];
  const indexSize=indices.componentType===5123?2:4;
  const vertices: Vector4[]=[];
  for(let i=0;i<indices.count;i++) {
    const offset=binaryStart+iv.byteOffset+(indices.byteOffset??0)+i*indexSize;
    const index=indexSize===2?glb.readUInt16LE(offset):glb.readUInt32LE(offset);
    const start=binaryStart+pv.byteOffset+(positions.byteOffset??0)+index*(pv.byteStride??12);
    vertices.push(new Vector4(...[0,1,2].map(axis=>glb.readFloatLE(start+axis*4)+node.translation[axis]),1)
      .applyMatrix4(camera.matrixWorldInverse).applyMatrix4(camera.projectionMatrix));
  }
  const triangles: Vector4[][]=[];
  for(let i=0;i<vertices.length;i+=3)triangles.push(vertices.slice(i,i+3));
  const coverage=projectedCoverage(triangles,{left:feet.x-0.04,right:feet.x+0.04,
    bottom:Math.min(feet.y,head.y),top:Math.max(feet.y,head.y)});
  console.log(JSON.stringify({x,aspect,canopyCoverage:coverage}));
  // Narrow static regression budget, NOT a general visual acceptance threshold.
  // Baseline was 12.7–23.1%; keep all existing visibility/scale gates too.
  expect(coverage.screenFraction).toBeLessThan(0.06);
  // The roof may now be out of the picture altogether.
  expect(coverage.actionSamples).toBeGreaterThan(0);
  expect(coverage.screenFraction).toBeLessThanOrEqual(1);
  expect(canopy.y).toBeLessThan(-0.4);
  expect(camera.position.z).toBeGreaterThanOrEqual(81);
  expect(rig.diagnostics.contextVisible).toBe(rig.diagnostics.contextPlayers);
  expect(rig.diagnostics.landingVisible).toBe(true);
  expect(Math.abs(head.y-feet.y)*360).toBeGreaterThan(36);
});
