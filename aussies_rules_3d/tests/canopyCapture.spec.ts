import { it, expect } from 'vitest';
import { BoxGeometry, Group, Mesh, PerspectiveCamera } from 'three';
import { createCanopyCapture } from '../src/render/canopyCapture';
it('uses actual camera and inherited world transforms with paired tick',()=>{
  const stadium=new Group(),parent=new Group();stadium.add(parent);parent.position.x=20;
  const mesh=new Mesh(new BoxGeometry(2,2,1));mesh.name='BenchCanopy.test';parent.add(mesh);
  const measure=createCanopyCapture(stadium);
  const camera=new PerspectiveCamera(60,16/9,0.1,100);camera.position.set(20,0,10);camera.lookAt(20,0,0);
  const sample=measure(camera,{x:20,y:0,z:0},12);
  expect(sample.tick).toBe(12);expect(sample.status).toBe('measured');
  if(sample.status!=='measured')throw new Error('expected measurement');
  expect(sample.screenFraction).toBeGreaterThan(0);expect(sample.actionOverlap).toBeGreaterThan(0.5);
  camera.position.x=0;camera.lookAt(0,0,0);
  const outside=measure(camera,{x:0,y:0,z:0},14);
  if(outside.status!=='measured')throw new Error('expected measurement');
  expect(outside.screenFraction).toBe(0);
});
it('reports unavailable action region rather than projecting through near plane',()=>{
  const g=new Group(),mesh=new Mesh(new BoxGeometry());mesh.name='BenchCanopy.test';g.add(mesh);
  const measure=createCanopyCapture(g),camera=new PerspectiveCamera();
  expect(measure(camera,{x:0,y:0,z:0},2).status).toBe('action-region-crosses-near-plane');
  expect(()=>createCanopyCapture(new Group())).toThrow('Missing');
});
it('initializes from the real stadium through GLTFLoader name sanitization',async()=>{
  const { readFileSync }=await import('node:fs');
  const { GLTFLoader }=await import('three/addons/loaders/GLTFLoader.js');
  const bytes=readFileSync('public/assets/stadium.glb');
  const gltf=await new GLTFLoader().parseAsync(bytes.buffer.slice(bytes.byteOffset,bytes.byteOffset+bytes.byteLength),'');
  const names: string[]=[];gltf.scene.traverse(obj=>{if(obj.userData.name?.startsWith('BenchCanopy.'))names.push(obj.name);});
  expect(names).toHaveLength(2);expect(names.every(name=>!name.includes('.'))).toBe(true);
  const measure=createCanopyCapture(gltf.scene);
  const camera=new PerspectiveCamera(46,16/9,0.5,1600);camera.position.set(-4,18,82);camera.lookAt(0,1,70);
  const sample=measure(camera,{x:0,y:1,z:70},2);
  expect(sample.status).toBe('measured');expect(sample.meshes).toHaveLength(2);
  if(sample.status!=='measured')throw new Error('expected measurement');
  expect(sample.screenFraction).toBeGreaterThan(0);
});
