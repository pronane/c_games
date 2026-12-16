/**
 * Learned transition scorer (#831): a TS port of the shared C matcher in
 * `shared/arena_motion/learned_match.{h,c}`, operating on the engine's native
 * 24-dim feature rows (the `.amlm` metric is trained on exactly this layout —
 * see motionFeatureLayout.ts, which must stay byte-identical to the bake).
 *
 * Cost semantics follow the C `am_match_cost`:
 *   d_k   = clamp(round((q_k - r_k) * in_scale_q16[k] / 2^16), ±2^22)
 *   y_i   = floor((Σ_{k≤i} L[i*24+k] * d_k) / 2^16)      (L lower-tri, Q15)
 *   cost  = Σ y_i², saturating at 2^62
 *
 * Determinism: all arithmetic is IEEE-754 float64 in a fixed op order, so the
 * same inputs always give bit-identical results inside this engine. Cross-
 * runtime bit-equality with the C engine is NOT claimed — the C harness
 * (`shared/arena_motion/tests/learned_match_ab.c`) remains the authority for
 * the measured A/B numbers in LEARNED_MATCH.md.
 *
 * Model format (pinned by the C tests and sprite_forge/tools/test_learned_match.py):
 *   header  u32 x4 little-endian { magic 0x314D4C41 "AML1", version 1, dims 24, 0 }
 *   body    i32 in_scale_q16[24] | i32 L[576] | weights_sha256[32] |
 *           trainer[64] | training_data[256] | training_licence[128] | created_utc[32]
 * Licence gate: training_licence must start "CLEARED:" and trainer must be
 * non-empty, or the model refuses to load (#831 licence gate, same as C).
 */
import { DIMENSIONS } from './motionFeatureLayout';
import { MotionFormatError } from './clipMeta';

export type MatchMode = 'database' | 'learned' | 'hybrid';

const ALM_MAGIC = 0x314d4c41;
const ALM_VERSION = 1;
const ALM_D_CLAMP = 1 << 22;
const ALM_COST_CAP = 4611686018427387904; /* 2^62, same saturation as the C */
const PROVENANCE_LEN = 32 + 64 + 256 + 128 + 32;

export interface LearnedModel {
  readonly dims: number;
  readonly inScaleQ16: Int32Array;
  readonly L: Int32Array;
  readonly weightsSha256: Uint8Array;
  readonly trainer: string;
  readonly trainingData: string;
  readonly trainingLicence: string;
  readonly createdUtc: string;
}

function u32LE(b: Uint8Array, off: number): number {
  return (b[off] | (b[off + 1] << 8) | (b[off + 2] << 16) | (b[off + 3] << 24)) >>> 0;
}

function i32LE(b: Uint8Array, off: number): number {
  return b[off] | (b[off + 1] << 8) | (b[off + 2] << 16) | (b[off + 3] << 24);
}

function cString(b: Uint8Array): string {
  let end = b.length;
  while (end > 0 && b[end - 1] === 0) end--;
  return new TextDecoder('utf-8', { fatal: false }).decode(b.subarray(0, end));
}

/** Parse a `.amlm` model. Throws MotionFormatError on any mismatch or when the
 * licence gate refuses the model (mirrors am_match_load returning 0). */
export function parseLearnedModel(data: ArrayBuffer | Uint8Array): LearnedModel {
  const bytes = data instanceof Uint8Array ? data : new Uint8Array(data);
  const dims = DIMENSIONS;
  const bodyLen = dims * 4 + dims * dims * 4 + PROVENANCE_LEN;
  if (bytes.length !== 16 + bodyLen) {
    throw new MotionFormatError(`Learned model must be ${16 + bodyLen} bytes; got ${bytes.length}.`);
  }
  if (u32LE(bytes, 0) !== ALM_MAGIC) throw new MotionFormatError('Learned model magic differs from AML1.');
  if (u32LE(bytes, 4) !== ALM_VERSION) throw new MotionFormatError(`Unsupported learned model version; expected ${ALM_VERSION}.`);
  if (u32LE(bytes, 8) !== dims) throw new MotionFormatError(`Learned model must have ${dims} dimensions.`);

  let off = 16;
  const inScaleQ16 = new Int32Array(dims);
  for (let i = 0; i < dims; i++) {
    inScaleQ16[i] = i32LE(bytes, off + i * 4);
    if (inScaleQ16[i] <= 0) throw new MotionFormatError(`Learned model in_scale_q16[${i}] must be positive.`);
  }
  off += dims * 4;
  const L = new Int32Array(dims * dims);
  for (let i = 0; i < dims * dims; i++) L[i] = i32LE(bytes, off + i * 4);
  off += dims * dims * 4;
  const weightsSha256 = bytes.slice(off, off + 32);
  off += 32;
  const trainer = cString(bytes.subarray(off, off + 64));
  off += 64;
  const trainingData = cString(bytes.subarray(off, off + 256));
  off += 256;
  const trainingLicence = cString(bytes.subarray(off, off + 128));
  off += 128;
  const createdUtc = cString(bytes.subarray(off, off + 32));

  /* licence gate: only models trained on cleared data may load (#831).
   * Mirrors the C checks: strncmp(training_licence, "CLEARED:", 8) == 0 and
   * trainer[0] != 0. */
  if (!trainingLicence.startsWith('CLEARED:')) {
    throw new MotionFormatError('Learned model training data is not licence-cleared.');
  }
  if (trainer.length === 0 || trainer.charCodeAt(0) === 0) {
    throw new MotionFormatError('Learned model has no trainer provenance.');
  }

  return { dims, inScaleQ16, L, weightsSha256, trainer, trainingData, trainingLicence, createdUtc };
}

/** Mahalanobis transition cost (see module comment for the exact semantics). */
export function learnedCost(model: LearnedModel, query: Float32Array | number[], row: Float32Array | number[]): number {
  const dims = model.dims;
  const d = new Int32Array(dims);
  for (let k = 0; k < dims; k++) {
    const diff = query[k] - row[k];
    if (!Number.isFinite(diff)) return ALM_COST_CAP;
    /* C lround rounds halves away from zero; Math.round rounds toward +inf. */
    const scaled = diff * (model.inScaleQ16[k] / 65536);
    let q = scaled >= 0 ? Math.round(scaled) : -Math.round(-scaled);
    if (q > ALM_D_CLAMP) q = ALM_D_CLAMP;
    if (q < -ALM_D_CLAMP) q = -ALM_D_CLAMP;
    d[k] = q;
  }
  let cost = 0;
  for (let i = 0; i < dims; i++) {
    let y = 0;
    for (let k = 0; k <= i; k++) y += model.L[i * dims + k] * d[k];
    y = Math.floor(y / 65536);
    const sq = y * y;
    if (cost > ALM_COST_CAP - sq) return ALM_COST_CAP;
    cost += sq;
  }
  return cost;
}
