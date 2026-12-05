const WIDTH=1440, HEIGHT=810;
function captureWindowOptions() {
  // Window decorations must not subtract platform-dependent title-bar pixels.
  return {width:WIDTH,height:HEIGHT,useContentSize:true,frame:false};
}
async function assertCaptureViewport(webContents) {
  const viewport=await webContents.executeJavaScript('({width:innerWidth,height:innerHeight})');
  if(viewport?.width!==WIDTH||viewport?.height!==HEIGHT)
    throw new Error(`Capture viewport mismatch: expected ${WIDTH}x${HEIGHT}, got ${JSON.stringify(viewport)}`);
  return viewport;
}
module.exports={captureWindowOptions,assertCaptureViewport};
