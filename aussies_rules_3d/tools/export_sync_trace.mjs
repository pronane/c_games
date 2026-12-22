/** Aussie-only adapter to the existing shared am-sync-trace-v1 contract. */
import fs from 'node:fs';
import path from 'node:path';
import { pathToFileURL } from 'node:url';
export function exportTrace(recording, states) {
  if(!recording.complete||recording.simulationHz!==60||recording.ticksPerFrame!==2||states.length!==recording.frames.length||!states.length)
    throw new Error('Expected complete 60Hz/two-tick recording');
  const events=[],samples=[];let previous=[];
  const fixture=states[0].fixture;
  for(const [i,s] of states.entries()){
    if(s.fixture!==fixture||s.tick!==(i+1)*2||s.simulationSeconds!==s.tick/60)throw new Error('Misaligned capture');
    if(!Array.isArray(s.events)||s.events.length<previous.length||JSON.stringify(s.events.slice(0,previous.length))!==JSON.stringify(previous))
      throw new Error('Truncated/changed event history');
    for(const e of s.events.slice(previous.length)){
      if(!Number.isInteger(e.tick)||e.tick<1||e.tick>s.tick||typeof e.type!=='string'||!e.type)throw new Error('Invalid authoritative event');
      events.push({event_id:events.length,sim_tick:e.tick,sim_time:e.tick/60,event_type:e.type,
        action:e.type,meta:{player_id:e.playerId??null,text:e.text??null}});
    }
    previous=s.events;
    const pose=s.tracePose;
    if(!pose||typeof pose.pose_drawn!=='boolean')throw new Error('Missing rendered observation');
    for(const key of ['actor_pos','prop_pos'])if(!Array.isArray(pose[key])||pose[key].length!==3||!pose[key].every(Number.isFinite))
      throw new Error('Invalid rendered position');
    samples.push({sample_id:i,sim_tick:s.tick,sim_time:s.tick/60,pose_drawn:pose.pose_drawn,
      actor_pos:pose.actor_pos,prop_pos:pose.prop_pos,joints:{}});
  }
  return {schema_version:'am-sync-trace-v1',client:'aussie_rules',scenario:fixture,mode:'default',
    sim_hz:60,render_hz:30,
    coordinate_spaces:{actor_pos:'three_world',prop_pos:'three_world',joints:'three_world',
      units:'m',origin:'field',up_axis:'y',actor_pos_role:'rendered_root',
      prop_pos_role:'rendered_prop',joints_role:'not_captured'},
    expectations:{max_tick_gap:2,max_time_skew_s:0,
      require_unique_sample_ids:true,require_unique_sim_ticks:true,min_pose_drawn_ratio:1},
    client_events:events,render_samples:samples};
}
if(process.argv[1]&&import.meta.url===pathToFileURL(path.resolve(process.argv[1])).href){
  const root=process.argv[2],out=process.argv[3];
  if(!root||!out)throw new Error('Usage: export_sync_trace.mjs RECORDING_DIR OUTPUT_JSON');
  const recording=JSON.parse(fs.readFileSync(path.join(root,'recording.json')));
  const states=recording.frames.map(f=>JSON.parse(fs.readFileSync(path.join(root,f.state))));
  fs.writeFileSync(out,JSON.stringify(exportTrace(recording,states),null,2));
}
