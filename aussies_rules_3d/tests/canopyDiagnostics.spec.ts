import { it, expect } from 'vitest';
import { pathToFileURL } from 'node:url';
import path from 'node:path';
const load=()=>import(/* @vite-ignore */ pathToFileURL(path.resolve('tools/canopy_diagnostics.mjs')).href);
const frame=(tick=2)=>({tick,cameraProjection:Array(16).fill(0),cameraWorldInverse:Array(16).fill(0),
  canopy:{tick,status:'measured',screenFraction:0.2,actionOverlap:0}});
it('summarizes paired diagnostic evidence and explicitly labels legacy absence',async()=>{
  const {canopyDiagnostics}=await load();
  expect(canopyDiagnostics([{}]).status).toContain('unavailable');
  const second=frame(4);second.canopy.screenFraction=0.4;second.canopy.actionOverlap=0.5;
  expect(canopyDiagnostics([frame(),second])).toMatchObject({frames:2,peakTick:4,peakScreenFraction:0.4,potentialOverlapFrames:1});
});
it('rejects missing matrices, partial telemetry, invalid fractions and tick mismatches',async()=>{
  const {canopyDiagnostics}=await load();
  const bad=frame();bad.canopy.tick=9;
  expect(()=>canopyDiagnostics([bad])).toThrow('Misaligned');
  expect(()=>canopyDiagnostics([frame(),{}])).toThrow('Partial');
  expect(()=>canopyDiagnostics([{...frame(),cameraProjection:[]}])).toThrow('matrix');
  bad.canopy.tick=2;bad.canopy.screenFraction=NaN;
  expect(()=>canopyDiagnostics([bad])).toThrow('coverage');
});
