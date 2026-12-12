import { it, expect } from 'vitest';
import { BoxGeometry, Group, Mesh, MeshBasicMaterial, PerspectiveCamera } from 'three';
import { createStadiumCutaway } from '../src/render/stadiumCutaway';
it('cuts only foreground intersected stadium sections and restores them when the view clears', () => {
  const stadium = new Group();
  const roof = new Mesh(new BoxGeometry(8,8,1), new MeshBasicMaterial()); roof.position.z = 5; roof.name = 'roof';
  const distant = roof.clone(); distant.position.z = -10; distant.name = 'far';
  const unrelated = roof.clone(); unrelated.position.x = 50;
  stadium.add(roof, distant, unrelated);
  const camera = new PerspectiveCamera(); camera.position.set(0,0,10);
  const cut = createStadiumCutaway(stadium);
  expect(cut(camera,[{x:0,y:0,z:0}])).toEqual(['roof']);
  expect(roof.visible).toBe(false); expect(distant.visible).toBe(true);expect(unrelated.visible).toBe(true);
  expect(cut(camera,[{x:0,y:0,z:0}])).toEqual(['roof']);
  camera.position.set(20,0,10);
  expect(cut(camera,[{x:20,y:0,z:0}])).toEqual([]);
  expect(roof.visible).toBe(true);
});
it('does not reveal a mesh that was hidden before cutaway evaluation', () => {
  const stadium = new Group(); const mesh = new Mesh(new BoxGeometry(8,8,1),new MeshBasicMaterial());
  mesh.visible=false; mesh.position.z=5;stadium.add(mesh);
  const camera=new PerspectiveCamera();camera.position.z=10;
  const cut=createStadiumCutaway(stadium);
  cut(camera,[{x:0,y:0,z:0}]);cut(camera,[]);
  expect(mesh.visible).toBe(false);
});
