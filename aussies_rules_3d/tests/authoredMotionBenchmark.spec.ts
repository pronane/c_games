import { execFileSync } from 'node:child_process';
import { createHash } from 'node:crypto';
import { readFileSync } from 'node:fs';
import { createRequire } from 'node:module';
import { expect, it } from 'vitest';
import { MotionDatabase } from '../src/motion';

const native = process.env.MOTION_AUTHORED_NATIVE;
it.skipIf(!native)('compares authored locomotion queries and near-tie costs', async () => {
  const file = readFileSync(new URL('../public/assets/afl_motion_features.json', import.meta.url));
  const source = JSON.parse(file.toString());
  type Row = { features: number[]; category: string; ballState: string };
  const rows = (source.rows as Row[]).filter(row => row.category === 'Locomotion' && row.ballState === 'Possessed');
  expect(rows.length).toBeGreaterThan(1);
  const db = MotionDatabase.parse({ ...source, rows });
  const { stdDev } = source.normalization;
  const distance = (a: ArrayLike<number>, b: ArrayLike<number>) => source.weights.reduce(
    (sum: number, weight: number, dim: number) => sum + weight * ((a[dim] - b[dim]) / stdDev[dim]) ** 2, 0);
  const vectors = rows.map(row => Float32Array.from(row.features));
  const midpoints = vectors.map((a, i) => {
    let nearest = -1;
    let best = Infinity;
    for (let j = 0; j < vectors.length; j++) {
      if (i === j) continue;
      const cost = distance(a, vectors[j]);
      if (cost > 0 && cost < best) { best = cost; nearest = j; }
    }
    if (nearest < 0) throw new Error('No distinct neighbor');
    return a.map((value, dim) => (value + vectors[nearest][dim]) / 2);
  });
  const queries = [...vectors, ...midpoints];
  const start = performance.now();
  const ts = queries.map(features => db.trySearch({ features, category: 'Locomotion', ball: 'Possessed', intent: 'move' })?.rowIndex);
  const tsMs = performance.now() - start;
  const input = [`${rows.length} ${queries.length}`, stdDev.join(' '), source.weights.join(' '),
    ...[...vectors, ...queries].map(row => row.join(' '))].join('\n');
  const c = JSON.parse(execFileSync(native!, { input, encoding: 'utf8' }));
  expect(c.matches).toHaveLength(queries.length);
  const wasmPath = process.env.MOTION_AUTHORED_WASM;
  let wasm: { matches: number[]; elapsedMs: number; bytes: number } | undefined;
  if (wasmPath) {
    const bytes = readFileSync(wasmPath);
    const load = createRequire(import.meta.url)(`${wasmPath}.cjs`);
    const module = await load({ wasmBinary: Uint8Array.from(bytes) });
    module._authored_reset();
    const offset = module._authored_input() / Float32Array.BYTES_PER_ELEMENT;
    const write = (values: ArrayLike<number>) => module.HEAPF32.set(values, offset);
    for (const row of vectors) {
      write(row);
      expect(module._authored_add()).toBe(1);
    }
    write(source.weights);
    expect(module._authored_weights()).toBe(1);
    write(stdDev);
    module._authored_scales();
    const wasmStart = performance.now();
    const matches = queries.map(query => { write(query); return module._authored_query(); });
    wasm = { matches, elapsedMs: performance.now() - wasmStart, bytes: bytes.length };
  }
  let equivalentTies = 0;
  let nearTies = 0;
  let wasmEquivalentTies = 0;
  for (const [i, q] of queries.entries()) {
    const costs = vectors.map(row => distance(q, row));
    const [best, second] = [...costs].sort((a, b) => a - b);
    const tolerance = 1e-6 * Math.max(1, best);
    if (i >= vectors.length && second - best <= tolerance) nearTies++;
    const winners = [c.matches[i], ts[i], ...(wasm ? [wasm.matches[i]] : [])];
    for (const winner of winners) {
      expect(costs[winner] - best, `query ${i}, winner ${winner}`).toBeLessThanOrEqual(tolerance);
    }
    if (second - best > tolerance) {
      for (const winner of winners) expect(winner).toBe(c.matches[i]);
    } else {
      if (c.matches[i] !== ts[i]) equivalentTies++;
      if (wasm && wasm.matches[i] !== c.matches[i]) wasmEquivalentTies++;
    }
  }
  expect(nearTies).toBeGreaterThan(0);
  console.log(`MOTION_AUTHORED ${JSON.stringify({ corpus: createHash('sha256').update(file).digest('hex'), rows: rows.length,
    queries: queries.length, nearTies, equivalentTies, nativeCpuMs: c.queryMs, tsElapsedMs: tsMs, wasm: wasm ? { elapsedMs: wasm.elapsedMs, bytes: wasm.bytes, equivalentTies: wasmEquivalentTies } : null })}`);
});
