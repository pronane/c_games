import { it, expect } from 'vitest';
import path from 'node:path';
import { pathToFileURL } from 'node:url';
import { mkdtempSync,writeFileSync,readFileSync,rmSync } from 'node:fs';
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
  expect(trace.coordinate_spaces).toMatchObject({actor_pos:'three_world',prop_pos:'three_world',
    joints:'three_world',units:'m',up_axis:'y',actor_pos_role:'rendered_root',
    prop_pos_role:'rendered_prop',joints_role:'not_captured'});
  const dir=mkdtempSync(path.join(tmpdir(),'afl-trace-'));
  try{const file=path.join(dir,'trace.json');writeFileSync(file,JSON.stringify(trace));
    const result=spawnSync('python3',['../shared/arena_motion/trace_validator.py',file],{encoding:'utf8'});
    expect(result.status,result.stdout+result.stderr).toBe(0);
    const wrapper=spawnSync('python3',['tools/validate_sync_trace.py',file],{encoding:'utf8',env:{...process.env,GITHUB_SHA:'test-sha'}});
    expect(wrapper.status,wrapper.stdout+wrapper.stderr).toBe(0);
    const report=JSON.parse(readFileSync(path.join(dir,'sync-trace-default-report.json'),'utf8'));
    expect(report.valid).toBe(true);expect(report.evidence.sha).toBe('test-sha');
    expect(report.metrics.geometry.coordinate_status).toBe('declared_shared_frame');
    expect(report.metrics.geometry.contact_geometry_eligible).toBe(false);
    writeFileSync(file,'{}');
    expect(spawnSync('python3',['tools/validate_sync_trace.py',file]).status).toBe(1);
    expect(JSON.parse(readFileSync(path.join(dir,'sync-trace-default-report.json'),'utf8')).valid).toBe(false);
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
