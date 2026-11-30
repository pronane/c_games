/** Provenance validation, not visual acceptance. */
export function menuTransitionDiagnostics(states, ticks=0) {
  if(![0,600,1200].includes(ticks))throw new Error('Invalid menu ticks');
  if(!ticks){if(states.some(s=>s.menuHistory))throw new Error('Unexpected menu history');return null;}
  const first=states[0]?.menuHistory;
  if(!first||first.ticks!==ticks||first.view!==(ticks===600?'aerial':'wing'))throw new Error('Missing/wrong menu history');
  if(!Array.isArray(first.position)||first.position.length!==3||!first.position.every(Number.isFinite))throw new Error('Invalid menu pose');
  states.forEach((s,i)=>{
    if(JSON.stringify(s.menuHistory)!==JSON.stringify(first))throw new Error('Changing history');
    if(s.tick!==(i+1)*2||s.simulationSeconds!==s.tick/60)throw new Error('Leaked menu ticks');
    if(s.view!=='broadcast'||s.cameraOutsideBroadcastSide!==true)throw new Error('Invalid handoff');
  });
  return {demoTicks:ticks,demoView:first.view,firstMatchTick:states[0].tick,frames:states.length,
    limitation:'demo replay not rendered menu video; inspect transition imagery'};
}
