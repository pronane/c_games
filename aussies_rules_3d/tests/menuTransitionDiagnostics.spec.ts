import { it, expect } from 'vitest';
import { pathToFileURL } from 'node:url';
import path from 'node:path';
it('validates menu provenance, match tick separation and gameplay view/side',async()=>{
  const {menuTransitionDiagnostics:review}=await import(/* @vite-ignore */pathToFileURL(path.resolve('tools/menu_transition_diagnostics.mjs')).href);
  const frames=()=>[2,4].map(tick=>({tick,simulationSeconds:tick/60,view:'broadcast',cameraOutsideBroadcastSide:true,
    menuHistory:{ticks:600,view:'aerial',position:[0,30,0]}}));
  expect(review([{}])).toBeNull();expect(review(frames(),600).firstMatchTick).toBe(2);
  expect(()=>review([{}],600)).toThrow('history');expect(()=>review(frames(),0)).toThrow('Unexpected');
  const leaked=frames();leaked[0].tick=602;expect(()=>review(leaked,600)).toThrow('Leaked');
  const view=frames();view[0].view='aerial';expect(()=>review(view,600)).toThrow('handoff');
  const side=frames();side[0].cameraOutsideBroadcastSide=false;expect(()=>review(side,600)).toThrow('handoff');
  const history=frames();history[1].menuHistory.ticks=1200;expect(()=>review(history,600)).toThrow('Changing');
});
