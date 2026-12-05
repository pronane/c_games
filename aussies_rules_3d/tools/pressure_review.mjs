import { menuTransitionDiagnostics } from './menu_transition_diagnostics.mjs';
import { canopyDiagnostics } from './canopy_diagnostics.mjs';
import { contextDiagnostics } from './context_diagnostics.mjs';
/** Scenario-specific evidence checks; never asserts human/visual acceptance. */
import fs from 'node:fs';
import path from 'node:path';
const root = process.argv[2];
const recording = JSON.parse(fs.readFileSync(path.join(root, 'recording.json')));
if (!recording.complete || recording.frames.length !== 180) throw new Error('Incomplete pressure recording');
const states = recording.frames.map(f => JSON.parse(fs.readFileSync(path.join(root, f.state))));
const last = states.at(-1);
const events = new Set(states.flatMap(s => s.events ?? []).map(e => `${e.type}:${e.text}`));
const fail = [];
if (last.fixture === 'pressure-kick' && !events.has('stat:kick')) fail.push('missing kick');
if (last.fixture === 'pressure-handball' && !events.has('stat:handball')) fail.push('missing handball');
if (last.fixture === 'pressure-tackle' && !(last.tackleFunnel.counts.contact > 0)) fail.push('missing tackle contact');
if (states.some(s => !s.motionLoaded)) fail.push('motion fallback');
const aerial = ['aerial-contest', 'aerial-ground', 'boundary-kick', 'boundary-throw-in'].includes(last.fixture);
if (aerial) {
  if (states.some(s => !s.aerial || s.aerial.tick !== s.tick ||
    ![s.aerial.ball?.x, s.aerial.ball?.y, s.aerial.ball?.z].every(Number.isFinite))) fail.push('missing/misaligned aerial telemetry');
  if (last.fixture === 'aerial-contest' && !events.has('mark:undefined')) fail.push('missing aerial mark');
  if (last.fixture === 'aerial-ground' && !states.some(s => s.aerial?.ball.bounced)) fail.push('missing ground bounce');
  if (last.fixture === 'boundary-kick' && (!events.has('outOnTheFull:outOnTheFull') || !events.has('playOn:undefined'))) fail.push('missing boundary award/play-on');
  if (last.fixture === 'boundary-throw-in') {
    const first = states.findIndex(s => s.phase === 'throwIn');
    if (!events.has('throwIn:undefined') || first < 0 || !states.slice(first + 1).some(s => s.phase === 'live')) fail.push('missing throw-in return to live');
  }
}
const contextFailures = states.filter(s => s.camera.contextPlayers > 0 && s.camera.contextVisible < s.camera.contextPlayers).length;
const report = { fixture: last.fixture, frames: states.length, simulationSeconds: last.simulationSeconds,
  wallSeconds: recording.wallSeconds, playbackFps: recording.simulationHz / recording.ticksPerFrame,
  aerialTelemetry: aerial ? 'paired; action timing unavailable; spoil not implemented' : null,
  menuTransition: menuTransitionDiagnostics(states,Number(process.argv[3] ?? 0)),
  canopy: canopyDiagnostics(states),
  contextFailureGroups: contextDiagnostics(states),
  contextFailures, landingFailures: states.filter(s => !s.camera.landingVisible).length,
  tackleFunnel: last.tackleFunnel, events: [...events], fail, visualAcceptance: 'pending continuous human review' };
fs.writeFileSync(path.join(root, 'pressure-review.json'), JSON.stringify(report, null, 2));
// This is readable from workflow logs when artifact hosting is inaccessible.
console.log(`::notice title=Pressure baseline::${JSON.stringify(report)}`);
if (fail.length) process.exitCode = 1;
