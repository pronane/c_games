import { it, expect } from 'vitest';
import { MatchSim, emptyHumanIntent } from '../src/sim/match';
import { AFL_SETTINGS } from '../src/rules/types';
import { AERIAL_FIXTURES, setupAerialFixture, aerialObservation } from '../src/sim/aerialFixture';
for(const seed of [42, 0x5eed5eed])
for(const fixture of AERIAL_FIXTURES) it(`replays setup-only flight: ${fixture}, seed=${seed}`,()=>{
  const run=()=>{
    const sim=new MatchSim({...AFL_SETTINGS,seed});sim.start();
    const setup=setupAerialFixture(sim,fixture);
    const events: {tick:number;type:string;text?:string}[]=[], samples=[];
    for(let tick=1;tick<=720;tick++) {
      for(const e of sim.update(1/60,emptyHumanIntent())) events.push({tick,type:e.type,text:e.text});
      if(tick%2===0)samples.push(aerialObservation(sim,tick));
    }
    return {setup,events,samples};
  };
  const a=run();expect(a).toEqual(run());
  if(fixture==='aerial-contest') {
    expect(a.events.find(e=>e.type==='mark')?.tick).toBe(123);
    expect(a.samples.filter(s=>s.tick<123).every(s=>s.ball.holderId===null)).toBe(true);
  }
  if(fixture==='aerial-ground') {
    expect(a.samples.some(s=>s.ball.bounced)).toBe(true);
    expect(a.events.some(e=>e.type==='mark')).toBe(false);
  }
  if(fixture==='boundary-kick') {
    const award=a.events.find(e=>e.type==='freeKick' && e.text==='outOnTheFull');
    expect(award?.tick).toBe(33);
    expect(a.events.some(e=>e.type==='playOn' && e.tick>award!.tick)).toBe(true);
    expect(a.samples.some(s=>s.tick>33 && s.tick<205 && s.phase==='live')).toBe(true);
  }
  if(fixture==='boundary-throw-in') {
    const restart=a.events.find(e=>e.type==='throwIn');
    expect(restart).toBeDefined();
    expect(a.samples.some(s=>s.phase==='throwIn')).toBe(true);
    expect(a.samples.some(s=>s.tick>restart!.tick+66 && s.phase==='live')).toBe(true);
    expect(a.events.some(e=>e.type==='outOnTheFull')).toBe(false);
    expect(restart!.tick).toBe(3);
  }
  expect(a.samples).toHaveLength(360);
  expect(a.samples.every(s=>[s.ball.x,s.ball.y,s.ball.z].every(Number.isFinite))).toBe(true);
});

it('does not accept an attributed ball as a neutral throw-in fixture', () => {
  const sim=new MatchSim({...AFL_SETTINGS,seed:42});sim.start();
  setupAerialFixture(sim,'boundary-kick');
  expect(()=>setupAerialFixture(sim,'boundary-throw-in')).toThrow('fresh match');
});
