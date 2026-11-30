/** Compare simulation/camera passage, never pixels, speed, or GPU performance. */
import fs from 'node:fs';
import path from 'node:path';
const dirs = process.argv.slice(2);
if (dirs.length !== 2) throw new Error('Expected original and LOD capture directories');
const keys = ['scenario','tick','simulationSeconds','seed','phase','view','worldBall','ballNdc','cameraPosition','fov'];
const load = dir => {
  const recording = JSON.parse(fs.readFileSync(path.join(dir, 'recording.json')));
  if (!recording.complete || recording.frames.length !== 36 || recording.ticksPerFrame !== 30) throw new Error('Incomplete/wrong attract cadence');
  return recording.frames.map((frame, i) => {
    const s = JSON.parse(fs.readFileSync(path.join(dir, frame.state)));
    if (s.scenario !== 'attract' || s.tick !== (i + 1) * 30 || s.seed !== 0x5eed5eed || s.simulationSeconds !== s.tick / 60) throw new Error('Unexpected attract tick/seed/time');
    if (s.view !== ['broadcast','aerial','wing'][Math.floor(s.tick / 540) % 3] || typeof s.phase !== 'string') throw new Error('Missing attract view/phase');
    for (const k of ['worldBall','ballNdc','cameraPosition']) if (!Array.isArray(s[k]) || s[k].length !== 3 || !s[k].every(Number.isFinite)) throw new Error(`Invalid attract ${k}`);
    if (!Number.isFinite(s.fov)) throw new Error('Invalid lens');
    return Object.fromEntries(keys.map(k => [k, s[k]]));
  });
};
const a = load(dirs[0]), b = load(dirs[1]);
if (JSON.stringify(a) !== JSON.stringify(b)) throw new Error('Original/LOD simulation or camera passage differs');
console.log(`::notice title=Fixed-tick attract pair::${JSON.stringify({ frames: a.length, firstTick: a[0].tick, lastTick: a.at(-1).tick, simulationSeconds: 18, seed: a[0].seed, views: [...new Set(a.map(s => s.view))], matched: true, gpuBenchmark: false })}`);
