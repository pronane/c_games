/** Hidden/minimized windows may briefly report zero dimensions. Never divide by them. */
export function validViewport(width: number, height: number): boolean {
  return Number.isFinite(width) && Number.isFinite(height) && width >= 1 && height >= 1;
}
export function initialViewport(width: number, height: number) {
  return validViewport(width,height) ? {width,height} : {width:1440,height:810};
}
/** Ignore invalid resize events, retaining the last valid projection/drawing buffer. */
export function resizeViewport(camera: {aspect:number;updateProjectionMatrix():void},
  renderer: {setSize(width:number,height:number):void}, width:number,height:number) {
  if(!validViewport(width,height))return false;
  camera.aspect=width/height;
  camera.updateProjectionMatrix();
  renderer.setSize(width,height);
  return true;
}
