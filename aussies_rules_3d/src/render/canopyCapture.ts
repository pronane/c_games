import { Camera, Mesh, Object3D, Vector3, Vector4 } from 'three';
import { projectedCoverage, ScreenRect } from './projectedCoverage';

/** Manual evidence only. Cache static world-space triangles, including parents' transforms. */
export function createCanopyCapture(stadium: Object3D) {
  stadium.updateWorldMatrix(true,true);
  const triangles: Vector4[][]=[];
  const meshes: string[]=[];
  stadium.traverse(object=>{
    // GLTFLoader sanitizes periods out of Object3D.name, preserving the
    // original glTF name in userData.name. Match the asset identity, not the
    // animation-binding-safe runtime spelling.
    const sourceName = object.userData.name ?? object.name;
    if(!(object instanceof Mesh)||!sourceName.startsWith('BenchCanopy.'))return;
    const position=object.geometry.getAttribute('position');
    const indices=object.geometry.getIndex();
    const count=indices?.count??position.count;
    if(count%3)throw new Error('Canopy geometry is not triangles');
    meshes.push(sourceName);
    for(let i=0;i<count;i+=3){
      const triangle: Vector4[]=[];
      for(let j=0;j<3;j++){
        const index=indices?indices.getX(i+j):i+j;
        triangle.push(new Vector4(position.getX(index),position.getY(index),position.getZ(index),1)
          .applyMatrix4(object.matrixWorld));
      }
      triangles.push(triangle);
    }
  });
  if(!triangles.length)throw new Error('Missing bench canopy geometry');
  return (camera: Camera, ball: {x:number;y:number;z:number}, tick:number)=>{
    camera.updateMatrixWorld(true);
    const projected=triangles.map(t=>t.map(v=>v.clone().applyMatrix4(camera.matrixWorldInverse)
      .applyMatrix4(camera.projectionMatrix)));
    // A 2m x 2m WORLD-aligned region around the ball, not player silhouettes.
    // Reject rectangles crossing the near plane rather than dividing behind-camera points.
    const corners: Vector3[]=[];
    for(const x of [-1,1])for(const y of [-1,1])for(const z of [-1,1]){
      const v=new Vector4(ball.x+x,ball.y+y,ball.z+z,1)
        .applyMatrix4(camera.matrixWorldInverse).applyMatrix4(camera.projectionMatrix);
      if(v.w<=0||v.z< -v.w)return {tick,status:'action-region-crosses-near-plane' as const,meshes};
      corners.push(new Vector3(v.x/v.w,v.y/v.w,v.z/v.w));
    }
    const action: ScreenRect={left:Math.min(...corners.map(v=>v.x)),right:Math.max(...corners.map(v=>v.x)),
      bottom:Math.min(...corners.map(v=>v.y)),top:Math.max(...corners.map(v=>v.y))};
    return {tick,status:'measured' as const,meshes,actionRegion:action,
      actionRegionKind:'projected world-aligned 2m cube around ball; not silhouettes',
      ...projectedCoverage(projected,action),
      limitation:'approximate grid union; no depth test; potential overlap only'};
  };
}
