import { MotionDatabase } from '../../src/motion/motionDatabase';

declare const BENCH_WASM: boolean;

async function run() {
  const start = performance.now();
  const response = await fetch('./corpus.json');
  if (!response.ok) throw new Error(`Corpus HTTP ${response.status}`);
  const source = await response.json();
  const rows = source.rows.filter((r: { category: string; ballState: string }) =>
    r.category === 'Locomotion' && r.ballState === 'Possessed');
  const vectors: Float32Array[] = rows.map((row: { features: number[] }) => Float32Array.from(row.features));
  const { stdDev } = source.normalization;
  const distance = (a: ArrayLike<number>, b: ArrayLike<number>) => source.weights.reduce(
    (sum: number, weight: number, d: number) => sum + weight * ((a[d] - b[d]) / stdDev[d]) ** 2, 0);
  const midpoints = vectors.map((a, i) => {
    let nearest = -1, best = Infinity;
    vectors.forEach((b, j) => {
      const cost = distance(a, b);
      if (i !== j && cost > 0 && cost < best) { nearest = j; best = cost; }
    });
    if (nearest < 0) throw new Error('No distinct authored neighbor');
    return a.map((value, d) => (value + vectors[nearest][d]) / 2);
  });
  const queries = [...vectors, ...midpoints];
  const initStart = performance.now();
  let query: (values: Float32Array) => number;
  if (BENCH_WASM) {
    const moduleUrl = new URL('./motion.mjs', document.baseURI).href;
    const { default: load } = await import(/* @vite-ignore */ moduleUrl);
    const module = await load();
    module._authored_reset();
    const offset = module._authored_input() / 4;
    const write = (values: ArrayLike<number>) => module.HEAPF32.set(values, offset);
    for (const row of vectors) {
      write(row);
      if (!module._authored_add()) throw new Error('WASM row rejected');
    }
    write(source.weights);
    if (!module._authored_weights()) throw new Error('WASM weights rejected');
    write(stdDev);
    module._authored_scales();
    query = values => { write(values); return module._authored_query(); };
  } else {
    const db = MotionDatabase.parse({ ...source, rows });
    query = features => db.trySearch({ features, category: 'Locomotion', ball: 'Possessed', intent: 'move' })?.rowIndex ?? -1;
  }
  const ready = performance.now();
  const matches = queries.map(query);
  const samples = Array.from({ length: 20 }, () => {
    const before = performance.now();
    const actual = queries.map(query);
    const elapsed = performance.now() - before;
    if (actual.some((winner, i) => winner !== matches[i])) throw new Error('Repeated match changed');
    return elapsed;
  }).sort((a, b) => a - b);
  const admissible = queries.map(q => {
    const costs = vectors.map(row => distance(q, row));
    const best = Math.min(...costs);
    return costs.flatMap((cost, i) => cost - best <= 1e-6 * Math.max(1, best) ? [i] : []);
  });
  if (matches.some((match, i) => !admissible[i].includes(match))) throw new Error('Non-conforming authored match');
  return { variant: BENCH_WASM ? 'wasm' : 'ts', rows: rows.length, queries: queries.length,
    startupMs: ready, workloadAndInitMs: ready - start, initMs: ready - initStart,
    medianMs: (samples[9] + samples[10]) / 2, p95Ms: samples[18], matches, admissible };
}

run().then(report => Object.assign(window, { motionBenchmark: report }),
  error => Object.assign(window, { motionBenchmarkError: String(error) }));
