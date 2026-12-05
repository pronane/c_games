import { Vector4 } from 'three';

/** Homogeneous frustum clipping, before perspective divide. */
export function clipTriangle(triangle: readonly Vector4[]): Vector4[] {
  if (triangle.length !== 3 || triangle.some(v => ![v.x,v.y,v.z,v.w].every(Number.isFinite)))
    throw new Error('Expected three finite clip-space vertices');
  let polygon = triangle.map(v => v.clone());
  const planes = [(v:Vector4)=>v.w+v.x,(v:Vector4)=>v.w-v.x,
    (v:Vector4)=>v.w+v.y,(v:Vector4)=>v.w-v.y,
    (v:Vector4)=>v.w+v.z,(v:Vector4)=>v.w-v.z];
  for (const distance of planes) {
    const output: Vector4[] = [];
    for (let i=0;i<polygon.length;i++) {
      const a=polygon[i],b=polygon[(i+1)%polygon.length];
      const da=distance(a),db=distance(b);
      if (da>=0) output.push(a);
      if ((da>=0)!==(db>=0)) output.push(a.clone().lerp(b,da/(da-db)));
    }
    polygon=output;
  }
  return polygon.filter(v=>v.w>1e-9);
}
export interface ScreenRect { left:number; right:number; bottom:number; top:number }
/**
 * Diagnostic raster union of projected triangles, not summed triangle areas.
 * Coordinates and optional action region are NDC. Samples are cell centres;
 * thin/subcell geometry can be missed. No depth test against players/scenery:
 * actionOverlap is potential overlap, NOT proven visual occlusion.
 */
export function projectedCoverage(triangles: readonly (readonly Vector4[])[],
  action?: ScreenRect, width=160, height=90) {
  if (!Number.isInteger(width)||!Number.isInteger(height)||width<1||height<1||width*height>4_000_000)
    throw new Error('Invalid diagnostic grid');
  if(action && (![action.left,action.right,action.bottom,action.top].every(Number.isFinite)
    ||action.left>=action.right||action.bottom>=action.top)) throw new Error('Invalid action rectangle');
  const mask=new Uint8Array(width*height);
  for(const triangle of triangles) {
    const polygon=clipTriangle(triangle).map(v=>({x:v.x/v.w,y:v.y/v.w}));
    if(polygon.length<3) continue;
    // Clip result is convex. Sample each grid cell once, merging all faces.
    for(let y=0;y<height;y++) for(let x=0;x<width;x++) {
      const index=y*width+x;if(mask[index])continue;
      const px=2*(x+0.5)/width-1,py=2*(y+0.5)/height-1;
      let positive=false,negative=false;
      for(let i=0;i<polygon.length;i++) {
        const a=polygon[i],b=polygon[(i+1)%polygon.length];
        const cross=(b.x-a.x)*(py-a.y)-(b.y-a.y)*(px-a.x);
        if(cross>1e-12)positive=true;if(cross< -1e-12)negative=true;
      }
      if(positive!==negative)mask[index]=1;
    }
  }
  let covered=0,actionSamples=0,overlap=0;
  for(let y=0;y<height;y++)for(let x=0;x<width;x++) {
    const hit=mask[y*width+x];covered+=hit;
    const px=2*(x+0.5)/width-1,py=2*(y+0.5)/height-1;
    if(action&&px>=action.left&&px<=action.right&&py>=action.bottom&&py<=action.top){actionSamples++;overlap+=hit;}
  }
  return {width,height,coveredSamples:covered,screenFraction:covered/(width*height),
    actionSamples,overlapSamples:overlap,actionOverlap:actionSamples?overlap/actionSamples:null};
}
