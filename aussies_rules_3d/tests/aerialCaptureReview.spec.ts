import { it, expect } from 'vitest';
import { mkdtempSync, writeFileSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { spawnSync } from 'node:child_process';
function review(options: { missing?: boolean; noRestart?: boolean; noLive?: boolean } = {}) {
  const dir=mkdtempSync(join(tmpdir(),'aerial-review-'));
  try {
    const frames=Array.from({length:180},(_,i)=>{
      const tick=(i+1)*2,state=`state-${i}.json`;
      writeFileSync(join(dir,state),JSON.stringify({fixture:'boundary-throw-in',tick,simulationSeconds:tick/60,
        phase:i<40 || options.noLive?'throwIn':'live',
        aerial:options.missing?null:{tick,ball:{x:0,y:1,z:72}},
        camera:{contextPlayers:0,contextVisible:0,landingVisible:true},motionLoaded:true,tackleFunnel:{counts:{}},
        events:options.noRestart?[]:[{type:'throwIn'}]}));return {state};
    });
    writeFileSync(join(dir,'recording.json'),JSON.stringify({complete:true,frames,simulationHz:60,ticksPerFrame:2}));
    return spawnSync(process.execPath,['tools/pressure_review.mjs',dir],{encoding:'utf8'}).status;
  } finally {rmSync(dir,{recursive:true,force:true});}
}
it('accepts paired throw-in telemetry followed by live play',()=>{expect(review()).toBe(0);});
it('rejects missing paired telemetry, restart or return to live',()=>{
  for(const o of [{missing:true},{noRestart:true},{noLive:true}])expect(review(o)).not.toBe(0);
});
