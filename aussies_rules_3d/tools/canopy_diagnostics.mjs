/** Optional legacy-compatible diagnostic; never a visual acceptance gate. */
export function canopyDiagnostics(states) {
  const samples=states.filter(s=>s.canopy);
  if(!samples.length)return {status:'unavailable in source recording'};
  for(const s of samples){
    if(s.canopy.tick!==s.tick)throw new Error('Misaligned canopy telemetry');
    for(const key of ['cameraProjection','cameraWorldInverse'])
      if(!Array.isArray(s[key])||s[key].length!==16||!s[key].every(Number.isFinite))
        throw new Error('Missing canopy camera matrix');
    if(!['measured','action-region-crosses-near-plane'].includes(s.canopy.status))throw new Error('Unknown canopy status');
    if(s.canopy.status==='measured')for(const key of ['screenFraction','actionOverlap']){
      const value=s.canopy[key];
      if(key==='actionOverlap'&&value===null)continue;
      if(!Number.isFinite(value)||value<0||value>1)throw new Error('Invalid canopy coverage');
    }
  }
  if(samples.length!==states.length)throw new Error('Partial canopy telemetry');
  const measured=samples.filter(s=>s.canopy.status==='measured');
  const peak=measured.reduce((best,s)=>!best||s.canopy.screenFraction>best.canopy.screenFraction?s:best,null);
  return {status:'diagnostic only; not depth-tested occlusion',frames:samples.length,measuredFrames:measured.length,
    unavailableFrames:samples.length-measured.length,peakScreenFraction:peak?.canopy.screenFraction??null,
    peakTick:peak?.tick??null,potentialOverlapFrames:measured.filter(s=>s.canopy.actionOverlap>0).length,
    actionRegion:'projected 2m world-aligned cube around ball; not player silhouettes'};
}
