import { it, expect } from 'vitest';
import path from 'node:path';
import { pathToFileURL } from 'node:url';
import { mkdtempSync,writeFileSync,rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { spawnSync } from 'node:child_process';
const load=()=>import(/* @vite-ignore */pathToFileURL(path.resolve('tools/export_sync_trace.mjs')).href);
const states=()=>[2,4].map(tick=>({fixture:'boundary-throw-in',tick,simulationSeconds:tick/60,
  events:[{tick:1,type:'throwIn'}],tracePose:{pose_drawn:true,actor_pos:[1,0,2],prop_pos:[1,1,2]}}));
const recording={complete:true,simulationHz:60,ticksPerFrame:2,frames:[{},{}]};
it('exports separate events/observations and passes existing shared validator',async()=>{
  const {exportTrace}=await load();const trace=exportTrace(recording,states());
  expect(trace.client_events).toHaveLength(1);expect(trace.render_samples).toHaveLength(2);
  expect(trace.render_samples[0]).not.toHaveProperty('event_type');
  expect(trace.client_events[0]).not.toHaveProperty('prop_pos');
  const dir=mkdtempSync(path.join(tmpdir(),'afl-trace-'));
  try{const file=path.join(dir,'trace.json');writeFileSync(file,JSON.stringify(trace));
    const result=spawnSync('python3',['../shared/arena_motion/trace_validator.py',file],{encoding:'utf8'});
    expect(result.status,result.stdout+result.stderr).toBe(0);
  }finally{rmSync(dir,{recursive:true,force:true});}
});
it('rejects incomplete,missing,truncated or shifted evidence without inventing pose data',async()=>{
  const {exportTrace}=await load();
  expect(()=>exportTrace({...recording,complete:false},states())).toThrow('complete');
  const shifted=states();shifted[1].tick=5;expect(()=>exportTrace(recording,shifted)).toThrow('Misaligned');
  const truncated=states();truncated[1].events=[];expect(()=>exportTrace(recording,truncated)).toThrow('history');
  const missing=states();delete (missing[0] as {tracePose?:unknown}).tracePose;
  expect(()=>exportTrace(recording,missing)).toThrow('Missing');
});
