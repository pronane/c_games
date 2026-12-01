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
// Older sources may lack expanded telemetry. Never silently compare only one leg.
const expanded = ['cameraProjection','cameraWorldInverse','cameraQuaternion','cameraLens','viewport'];
for (const key of expanded) {
  const raw = dirs.map(dir => {
    const recording=JSON.parse(fs.readFileSync(path.join(dir,'recording.json')));
    return recording.frames.map(f=>JSON.parse(fs.readFileSync(path.join(dir,f.state)))[key]);
  });
  if(raw.every(leg=>leg.every(v=>v===undefined))) continue;
  if(raw.some(leg=>leg.some(v=>v===undefined))) throw new Error(`Partial camera identity: ${key}`);
  const size = {cameraProjection:16,cameraWorldInverse:16,cameraQuaternion:4,cameraLens:4,viewport:7}[key];
  if(raw.some(leg=>leg.some(v=>!Array.isArray(v)||v.length!==size||!v.every(Number.isFinite))))
    throw new Error(`Invalid camera identity: ${key}`);
  for(let i=0;i<a.length;i++){a[i][key]=raw[0][i];b[i][key]=raw[1][i];}
  keys.push(key);
}

const differences = [];
const maxima = {};
for (let i = 0; i < a.length; i++) for (const key of keys) {
  if (JSON.stringify(a[i][key]) !== JSON.stringify(b[i][key])) {
    const difference = { frame: i, tick: a[i].tick, key, original: a[i][key], lod: b[i][key] };
    differences.push(difference);
    const left = Array.isArray(a[i][key]) ? a[i][key] : [a[i][key]];
    const right = Array.isArray(b[i][key]) ? b[i][key] : [b[i][key]];
    if (left.length === right.length && left.every(Number.isFinite) && right.every(Number.isFinite)) {
      const delta = Math.max(...left.map((v,j) => Math.abs(v-right[j])));
      if (!maxima[key] || delta > maxima[key].maxAbsoluteDelta)
        maxima[key] = { maxAbsoluteDelta: delta, frame: i, tick: a[i].tick };
    }
  }
}
console.log(`::notice title=Attract pair full comparison::${JSON.stringify({frames:a.length,
  differingFields:differences.length, differingFrames:new Set(differences.map(d=>d.frame)).size,
  keys:[...new Set(differences.map(d=>d.key))], maxima})}`);
if (differences.length) {
  console.log(`::notice title=Attract pair first difference::${JSON.stringify(differences[0])}`);
  throw new Error(`Original/LOD simulation or camera passage differs: ${JSON.stringify(differences[0])}`);
}
console.log(`::notice title=Fixed-tick attract pair::${JSON.stringify({ frames: a.length, firstTick: a[0].tick, lastTick: a.at(-1).tick, simulationSeconds: 18, seed: a[0].seed, views: [...new Set(a.map(s => s.view))], matched: true, gpuBenchmark: false })}`);
