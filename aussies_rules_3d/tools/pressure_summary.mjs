import { contextDiagnostics } from './context_diagnostics.mjs';
/** Republish compact facts, not a visual score. Never advances gameplay. */
import fs from 'node:fs';
import path from 'node:path';
import crypto from 'node:crypto';
const root = process.argv[2];
const read = f => JSON.parse(fs.readFileSync(path.join(root, f)));
const r = read('recording.json');
const p = read('pressure-review.json');
if (!r.complete || r.frames.length !== 180 || p.fail.length) throw new Error('Source is incomplete or failed scenario review');
const video = fs.readFileSync(path.join(root, 'review.mp4'));
if (video.subarray(4, 8).toString() !== 'ftyp') throw new Error('Invalid MP4 header');
const notice = (title, value) => console.log(`::notice title=${title}::${JSON.stringify(value)}`);
notice('Pressure proof', { sourceRun: process.env.SOURCE_RUN, fixture: p.fixture, frames: p.frames,
  simulationSeconds: p.simulationSeconds, playbackFps: p.playbackFps, wallSeconds: p.wallSeconds,
  contextFailures: p.contextFailures, landingFailures: p.landingFailures, events: p.events,
  fail: p.fail, visualAcceptance: p.visualAcceptance });
notice('Pressure funnel', { counts: p.tackleFunnel.counts, heldTicks: p.tackleFunnel.heldTicks,
  pressureTicks: p.tackleFunnel.pressureTicks, units: p.tackleFunnel.units });
notice('Pressure video identity', { bytes: video.length, sha256: crypto.createHash('sha256').update(video).digest('hex'),
  exitReason: r.exitReason, budget: r.budget, simulatedPlayback: true, gpuBenchmark: false });

const states = r.frames.map(f => read(f.state));
notice('Pressure context failure ticks', { sourceRun: process.env.SOURCE_RUN, fixture: p.fixture, groups: contextDiagnostics(states) });
