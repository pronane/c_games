import { it, expect } from 'vitest';
import { Vector4 } from 'three';
import { clipTriangle, projectedCoverage } from '../src/render/projectedCoverage';
const v=(x:number,y:number,z=0,w=1)=>new Vector4(x,y,z,w);
const square=[[v(-1,-1),v(1,-1),v(1,1)],[v(-1,-1),v(1,1),v(-1,1)]];
it('unions shared and duplicate faces instead of summing areas',()=>{
  expect(projectedCoverage([...square,...square],undefined,40,40).screenFraction).toBe(1);
  expect(projectedCoverage([square[0]],undefined,100,100).screenFraction).toBeCloseTo(0.5,1);
});
it('clips near-plane crossings in homogeneous coordinates',()=>{
  const polygon=clipTriangle([v(-0.5,-0.5,-2),v(0.5,-0.5),v(0,0.5)]);
  expect(polygon).toHaveLength(4);
  expect(polygon.every(p=>p.z>=-p.w&&p.z<=p.w)).toBe(true);
  expect(projectedCoverage([[v(-1,-1,-2),v(1,-1,-2),v(0,1,-2)]]).screenFraction).toBe(0);
});
it('clips offscreen geometry before sampling and rejects fully behind-camera geometry',()=>{
  expect(projectedCoverage([[v(2,0),v(3,0),v(2,1)]]).coveredSamples).toBe(0);
  expect(projectedCoverage([[v(0,0,0,-1),v(1,0,0,-1),v(0,1,0,-1)]]).coveredSamples).toBe(0);
  const large=[[v(-3,-3),v(3,-3),v(0,3)]];
  expect(projectedCoverage(large).screenFraction).toBeGreaterThan(0.9);
});
it('reports potential action overlap separately from screen fraction',()=>{
  const right=square.map(t=>t.map(p=>v((p.x+1)/2,p.y)));
  const result=projectedCoverage(right,{left:-0.5,right:0.5,bottom:-0.5,top:0.5},100,100);
  expect(result.screenFraction).toBe(0.5);expect(result.actionOverlap).toBe(0.5);
  expect(projectedCoverage([], {left:2,right:3,bottom:2,top:3}).actionOverlap).toBeNull();
});
it('rejects malformed input and leaves source vertices unchanged',()=>{
  const before=square[0].map(p=>p.toArray());clipTriangle(square[0]);
  expect(square[0].map(p=>p.toArray())).toEqual(before);
  expect(()=>clipTriangle([v(NaN,0),v(0,0),v(1,1)])).toThrow('finite');
  expect(()=>projectedCoverage([],undefined,0,10)).toThrow('grid');
  expect(()=>projectedCoverage([],{left:1,right:0,bottom:0,top:1})).toThrow('rectangle');
});
