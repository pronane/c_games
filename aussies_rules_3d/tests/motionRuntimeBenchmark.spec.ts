import { execFileSync } from 'node:child_process';
import { readFileSync } from 'node:fs';
import { createRequire } from 'node:module';
import { gzipSync } from 'node:zlib';
import { expect, it } from 'vitest';
import { buildFeatures, groupWeights, MotionDatabase, NO_CONTACT } from '../src/motion';
import { DIMENSIONS, NAMES, TRAJECTORY_TIMES } from '../src/motion/motionFeatureLayout';

const ROWS = 1024;
const QUERIES = 2048;
const expected = Array.from({ length: QUERIES }, (_, i) => (i * 37) % ROWS);
const native = process.env.MOTION_RUNTIME_NATIVE;
const wasm = process.env.MOTION_RUNTIME_WASM;
const feet = new Float32Array(8);
const feature = (id: number) => buildFeatures(feet, id / 128, 1, 0, 0, 1, 0, NO_CONTACT);

it.skipIf(!native)('compares motion matching across runtime boundaries', async () => {
  const start = performance.now();
  const rows = Array.from({ length: ROWS }, (_, i) => ({ clipId: String(i), frameIndex: 0, phase: 0,
    category: 'Locomotion', ballState: 'None', features: Array.from(feature(i)) }));
  const mean = NAMES.map((_, j) => rows.reduce((total, row) => total + row.features[j], 0) / ROWS);
  const stdDev = NAMES.map((_, j) => Math.max(j < 4 ? .05 : .2, Math.sqrt(
    rows.reduce((total, row) => total + (row.features[j] - mean[j]) ** 2, 0) / ROWS)));
  const db = MotionDatabase.parse({ version: 2, featureSchemaVersion: 2, dimensions: DIMENSIONS,
    layout: NAMES, trajectoryTimes: TRAJECTORY_TIMES, space: 'facing_root_xz',
    normalization: { method: 'zscore', mean, stdDev }, weights: groupWeights(), rows });
  const ready = performance.now();
  const tsMatches = expected.map(id => Number(db.trySearch({ features: feature(id), category: 'Locomotion', ball: 'None', intent: 'move' })?.row.clipId));
  const tsQueryMs = performance.now() - ready;
  const { matches, ...nativeTimes } = JSON.parse(execFileSync(native!, { encoding: 'utf8' }));
  expect(matches).toEqual(expected);
  expect(tsMatches).toEqual(matches);
  const report: Record<string, unknown> = { rows: ROWS, queries: QUERIES, native: nativeTimes,
    ts: { prepareMs: ready - start, queryMs: tsQueryMs }, wasm: null };
  if (wasm) {
    const bytes = readFileSync(wasm);
    const compileStart = performance.now();
    const gluePath = `${wasm}.cjs`;
    const glue = readFileSync(gluePath);
    const load = createRequire(import.meta.url)(gluePath);
    const module = await load({ wasmBinary: Uint8Array.from(bytes) });
    const compileMs = performance.now() - compileStart;
    const call = (name: string) => module[`_${name}`] as (...args: number[]) => number;
    const prepStart = performance.now();
    expect(call('motion_prepare')()).toBe(1);
    const prepEnd = performance.now();
    const wasmMatches = expected.map(id => call('motion_query')(id));
    const scalarEnd = performance.now();
    const count = call('motion_batch')();
    const batchEnd = performance.now();
    const batchMatches = Array.from({ length: count }, (_, i) => call('motion_result')(i));
    const readEnd = performance.now();
    expect(wasmMatches).toEqual(matches);
    expect(batchMatches).toEqual(matches);
    report.wasm = { bytes: bytes.length, gzipBytes: gzipSync(bytes).length, glueBytes: glue.length, glueGzipBytes: gzipSync(glue).length, compileMs,
      prepareMs: prepEnd - prepStart, scalarMs: scalarEnd - prepEnd, batchMs: batchEnd - scalarEnd,
      readMs: readEnd - batchEnd };
  }
  console.log(`MOTION_RUNTIME ${JSON.stringify(report)}`);
});
