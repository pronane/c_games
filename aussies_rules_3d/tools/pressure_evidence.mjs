/** Bounded API-readable diagnostics; works for failed/partial recordings. */
import fs from 'node:fs';
import path from 'node:path';
const dir = process.argv[2];
const read = name => { try { return JSON.parse(fs.readFileSync(path.join(dir, name))); } catch { return null; } };
const names = fs.existsSync(dir) ? fs.readdirSync(dir) : [];
const states = names.filter(n => /^state-\d+\.json$/.test(n)).sort();
const recording = read('recording.json');
const first = states.length ? read(states[0]) : null;
const last = states.length ? read(states.at(-1)) : null;
const summary = { states: states.length, images: names.filter(n => /^frame-\d+\.png$/.test(n)).length,
  recording: recording ? { exitReason: recording.exitReason, budget: recording.budget, complete: recording.complete, frames: recording.frames?.length, ticksPerFrame: recording.ticksPerFrame, wallSeconds: recording.wallSeconds } : null,
  summary: read('summary.json'), first: first ? { tick: first.tick, fixture: first.fixture } : null,
  last: last ? { tick: last.tick, fixture: last.fixture, phase: last.phase, clip: last.clip, motionLoaded: last.motionLoaded } : null };
const notice = (title, value) => console.log(`::notice title=${title}::${String(value).replace(/%/g, '%25').replace(/\r/g, '%0D').replace(/\n/g, '%0A')}`);
notice('Pressure recovery summary', JSON.stringify(summary));
for (const file of ['console.log', 'electron.log']) {
  if (!fs.existsSync(path.join(dir, file))) continue;
  const lines = fs.readFileSync(path.join(dir, file), 'utf8').split(/\r?\n/)
    .filter(l => !l.startsWith('CAPTURE_STATE ') && !l.startsWith('AB_PLAY ') && !l.startsWith('AB_CAMSTAT '));
  for (const [i, line] of lines.slice(-16).entries()) notice(`Pressure ${file} ${i}`, line.slice(0, 1800));
}
