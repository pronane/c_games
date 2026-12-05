import { it, expect } from 'vitest';
import { PerspectiveCamera } from 'three';
import { initialViewport, resizeViewport } from '../src/render/viewport';
it('uses valid startup dimensions or an explicit finite fallback',()=>{
  expect(initialViewport(800,600)).toEqual({width:800,height:600});
  for(const [w,h] of [[0,0],[1440,0],[0,810],[NaN,810],[1440,Infinity],[-1,810]])
    expect(initialViewport(w,h)).toEqual({width:1440,height:810});
});
it('retains the full last valid projection and drawing buffer through invalid resize events',()=>{
  const camera=new PerspectiveCamera(46,16/9,0.5,1600);
  const sizes: number[][]=[];const renderer={setSize:(w:number,h:number)=>{sizes.push([w,h]);}};
  const before=camera.projectionMatrix.toArray();
  for(const [w,h] of [[0,0],[1440,0],[0,810],[NaN,810],[1440,Infinity],[-1,810]]){
    expect(resizeViewport(camera,renderer,w,h)).toBe(false);
    expect(camera.projectionMatrix.toArray()).toEqual(before);
    expect(camera.aspect).toBe(16/9);
  }
  expect(sizes).toEqual([]);
  expect(resizeViewport(camera,renderer,800,600)).toBe(true);
  expect(camera.aspect).toBe(4/3);expect(camera.projectionMatrix.elements.every(Number.isFinite)).toBe(true);
  expect(sizes).toEqual([[800,600]]);
});
