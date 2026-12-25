/**
 * Computer-against-computer match numbers, in the form docs/AFL_NUMBERS.md compares with the real AFL.
 *
 *   npx esbuild tools/real_numbers.ts --bundle --platform=node --format=esm --loader:.txt=text --outfile=/tmp/rn.mjs && node /tmp/rn.mjs 40
 */
import { AFL_SETTINGS } from '../src/rules/types'; import { attackGoalX, insideAttackArc } from '../src/rules/field'; import { MatchSim, emptyHumanIntent } from '../src/sim/match';
const n:any={};const a=(k:string,v=1)=>n[k]=(n[k]??0)+v;const shots:any={};const kl:number[]=[];const carry:number[]=[];
for(let seed=1;seed<=+(process.argv[2]??20);seed++){const sim=new MatchSim({...AFL_SETTINGS,seed,quarterSeconds:300},'afl',0);sim.attract=true;sim.start();let shot:any=null;let poss:number|null=null;let kicked:any=null;let inF=[false,false];let held=0,heldId=-1,run=0,src='';
 for(let i=0;i<36000;i++){const setK=sim.state.phase==='freeKick'&&!!sim.state.freeKick?.isSetShot;const pre=sim.state.players.map(p=>p.disposalWindup);const was=sim.state.ball.holderId;const ev=sim.update(1/60,emptyHumanIntent());const s=sim.state,b=s.ball;
  if(s.phase==='live')a('liveS',1/60);a('allS',1/60);
  const h=b.mode==='held'?s.players.find(p=>p.id===b.holderId)!:null;
  if(h){if(h.id!==heldId){if(heldId>=0)carry.push(run);heldId=h.id;run=0;a('possessions');}run+=Math.hypot(h.vx,h.vz)/60;}
  for(const t of [0,1] as const){const inside=(h?h.team===t:poss===t)&&insideAttackArc(b.x,b.z,t,s.ends);if(inside&&!inF[t])a('i50');inF[t]=insideAttackArc(b.x,b.z,t,s.ends);} if(h)poss=h.team;
  for(const e of ev){if(e.type==='stat'){a(e.text!);if(e.text==='kick'){const p=s.players.find(q=>q.id===e.playerId)!;const w=pre[s.players.indexOf(p)];kicked={x:p.x,z:p.z};if(w?.shot){const d=Math.hypot(attackGoalX(p.team,s.ends)-p.x,p.z);shot={d,set:setK};a(setK?'setShots':'openShots');}else shot=null;}}
   else if(e.type==='mark'){a('mark');const p=s.players.find(q=>q.id===e.playerId)!;if(insideAttackArc(p.x,p.z,p.team,s.ends))a('markI50');if(s.players.some(q=>q.team!==p.team&&!q.onBench&&Math.hypot(q.x-p.x,q.z-p.z)<2.4))a('contMark');if(kicked)kl.push(Math.hypot(p.x-kicked.x,p.z-kicked.z));}
   else if(e.type==='freeKick'){if(e.text!=='mark')a('free');} else a(e.type);
   if((e.type==='goal'||e.type==='behind')){if(shot){const k=`${shot.set?'set':'open'} ${shot.d<20?'0-20':shot.d<30?'20-30':shot.d<40?'30-40':shot.d<50?'40-50':'50+'}`;(shots[k]??=[0,0,0])[e.type==='goal'?0:1]++;}else a(e.type+'NoShot');shot=null;}
  }}}
const d=n.kick+n.handball;const r=(x:number)=>+(x/d).toFixed(4);kl.sort((x,y)=>x-y);carry.sort((x,y)=>x-y);
console.log({disp:d,perLiveMin:d/(n.liveS/60),perMin:d/(n.allS/60),kpH:n.kick/n.handball,mpK:n.mark/n.kick,tackle:r(n.tackle),free:r(n.free),goal:r(n.goal),behind:r(n.behind),acc:n.goal/(n.goal+n.behind),hitout:r(n.hitout),bounce:r(n.bounce),i50:r(n.i50),markI50perI50:n.markI50/n.i50,contMark:n.contMark/n.mark,spoil:r(n.spoil),shotsPerI50:(n.setShots+n.openShots)/n.i50,setShare:n.setShots/(n.setShots+n.openShots),ballUp:r(n.ballUp),throwIn:r(n.throwIn),markedKick:[kl[kl.length>>2],kl[kl.length>>1],kl[Math.floor(kl.length*.75)]],carry:[carry[carry.length>>1],carry[Math.floor(carry.length*.75)],carry[Math.floor(carry.length*.9)]],goalsPerI50:n.goal/n.i50});console.log(shots,n);
