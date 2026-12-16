/**
 * #831 shared learned tactical scorer — TypeScript port of the C reference
 * (shared/sports_core/ai_intent_ml.{h,c}). No external ML runtime: the .aai
 * (AAI1) format is two affine layers of quantised integers; this port runs the
 * exact same integer arithmetic on plain JS numbers (all products and sums fit
 * well inside the exact-integer range of doubles), so inference is bit-identical
 * to the C reference for the same model and Q15 features.
 *
 * Modes mirror the C semantics exactly:
 *   - 'rule' (default): the legacy TypeScript AI, scorer never consulted;
 *   - 'learned': scorer utilities rank candidates;
 *   - 'hybrid': scorer, with the 0.05 model-space confidence margin — when the
 *     learned winner differs from the rule winner and does not clear the
 *     margin, the rule utilities stand;
 *   - no model registered: every mode behaves as 'rule' (fallback contract).
 *
 * Cross-language parity is pinned in tests/ai_intent_ml.spec.ts against
 * tests/data/ai_golden.json — a fixture dumped from the C reference scorer
 * (shared/sports_core/tests/ai_golden_gen.c) covering 64 seeded states.
 */

export type AiMlMode = 'rule' | 'learned' | 'hybrid';

export const AI_INTENT_COUNT = 7;
export const AAI_IN_DIMS = 12;
export const AAI_HIDDEN = 16;
export const AAI_OUT_DIMS = 7;
/** Hybrid confidence margin, model space (C: AAI_HYBRID_MARGIN_MILLI 50). */
export const AAI_HYBRID_MARGIN = 0.05;

export interface AiMlModel {
  header: { magic: number; version: number; inDims: number; outDims: number };
  /** W1[hidden][inDims], Q15. */
  w1: Int32Array;
  /** b1[hidden], Q30. */
  b1: Int32Array;
  /** W2[outDims][hidden], Q15. */
  w2: Int32Array;
  /** b2[outDims], Q30. */
  b2: Int32Array;
  /** 512-byte provenance block (raw bytes). */
  provenance: Uint8Array;
}

/** lroundf: round half away from zero (C), not Math.round's half-up. */
export function lroundf(x: number): number {
  return x >= 0 ? Math.floor(x + 0.5) : Math.ceil(x - 0.5);
}

function clipInt(v: number, lo: number, hi: number): number {
  return v < lo ? lo : v > hi ? hi : v;
}

/** Parse an AAI1 model from raw bytes. Throws on a licence refusal or shape mismatch. */
export function loadAai(bytes: Uint8Array): AiMlModel {
  const bodyLen = AAI_HIDDEN * AAI_IN_DIMS * 4 + AAI_HIDDEN * 4 +
    AAI_OUT_DIMS * AAI_HIDDEN * 4 + AAI_OUT_DIMS * 4 + 512;
  if (bytes.length < 16 + bodyLen) {
    throw new Error('AAI: file too small');
  }
  const dv = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  const magic = dv.getUint32(0, true);
  const version = dv.getUint32(4, true);
  const inDims = dv.getUint32(8, true);
  const hidden = dv.getUint32(12, true);
  if (magic !== 0x31494141 || version !== 1 || inDims !== AAI_IN_DIMS || hidden !== AAI_HIDDEN) {
    throw new Error('AAI: bad header');
  }
  let off = 16;
  const w1 = new Int32Array(AAI_HIDDEN * AAI_IN_DIMS);
  for (let i = 0; i < w1.length; i++, off += 4) w1[i] = dv.getInt32(off, true);
  const b1 = new Int32Array(AAI_HIDDEN);
  for (let i = 0; i < b1.length; i++, off += 4) b1[i] = dv.getInt32(off, true);
  const w2 = new Int32Array(AAI_OUT_DIMS * AAI_HIDDEN);
  for (let i = 0; i < w2.length; i++, off += 4) w2[i] = dv.getInt32(off, true);
  const b2 = new Int32Array(AAI_OUT_DIMS);
  for (let i = 0; i < b2.length; i++, off += 4) b2[i] = dv.getInt32(off, true);
  const provenance = bytes.slice(off, off + 512);
  /* Provenance layout: [32 data-sha][64 trainer][256 provenance][128 licence][32 reserved]. */
  const provText = new TextDecoder('utf-8', { fatal: false }).decode(provenance.slice(352, 480));
  if (!provText.startsWith('CLEARED:')) {
    throw new Error('AAI: provenance licence gate refused this model');
  }
  return { header: { magic, version, inDims, outDims: AAI_OUT_DIMS }, w1, b1, w2, b2, provenance };
}

/**
 * Exact port of C ai_ml_infer: Q15 features -> Q15 utilities (0..32768).
 * h = clamp(z1 >> 15, 0, 6*32768) ReLU6; util = clamp(z2 >> 15, 0, 32768).
 * All arithmetic is exact integer maths in doubles (max |z| < 2^38).
 */
export function aiMlInfer(model: AiMlModel, x: Int32Array): Int32Array {
  const h = new Int32Array(AAI_HIDDEN);
  for (let j = 0; j < AAI_HIDDEN; j++) {
    let z = model.b1[j];
    for (let i = 0; i < AAI_IN_DIMS; i++) z += model.w1[j * AAI_IN_DIMS + i] * x[i];
    /* Math.floor(z/32768): JS >> would truncate to int32 first (z can exceed 2^31). */
    h[j] = clipInt(Math.floor(z / 32768), 0, 6 * 32768);
  }
  const out = new Int32Array(AAI_OUT_DIMS);
  for (let k = 0; k < AAI_OUT_DIMS; k++) {
    let z = model.b2[k];
    for (let j = 0; j < AAI_HIDDEN; j++) z += model.w2[k * AAI_HIDDEN + j] * h[j];
    out[k] = clipInt(Math.floor(z / 32768), 0, 32768);
  }
  return out;
}

/** Q15 features from raw player context — port of C ai_ml_features (12 dims). */
export interface AiFeatCtx {
  stamina01: number;
  distBall: number;
  nearestTeam: number;
  /** 0..4 forward/mid/back/ruck/keeper. */
  role: number;
  /** team possessing (0/1) or -1 loose. */
  teamInPossession: number;
  /** ball.pos - self.pos. */
  relX: number;
  relZ: number;
}

export function aiMlFeatures(ctx: AiFeatCtx): Int32Array {
  const f = new Int32Array(AAI_IN_DIMS);
  const c1 = (v: number) => lroundf(Math.min(1, Math.max(0, v)) * 32767);
  f[0] = c1(ctx.stamina01);
  f[1] = c1(ctx.distBall / 50);
  f[2] = c1(ctx.nearestTeam / 8);
  if (ctx.role >= 0 && ctx.role <= 4) f[3 + ctx.role] = 32767;
  f[8] = ctx.teamInPossession >= 0 ? 32767 : 0;
  f[9] = ctx.teamInPossession === -1 ? 32767 : 0;
  f[10] = c1(ctx.relX / 50);
  f[11] = c1(ctx.relZ / 50);
  return f;
}

/**
 * Rule-path utilities — port of C ai_score_intents' utility maths
 * (float32 semantics emulated with Math.fround so parity is exact against the
 * C fixture). Returns 7 utilities in 0..1.
 */
export function aiRuleUtilities(ctx: AiFeatCtx): number[] {
  const fround = Math.fround;
  const clamp01 = (v: number) => (Number.isFinite(v) ? (v < 0 ? 0 : v > 1 ? 1 : v) : 0);
  const stamina = clamp01(fround(ctx.stamina01));
  const distBall = fround(ctx.distBall);
  let nearestTeam = fround(ctx.nearestTeam);
  if (!Number.isFinite(nearestTeam) || nearestTeam > 1e8) nearestTeam = 8;
  const roleScore = new Array<number>(AI_INTENT_COUNT).fill(0.3);
  if (ctx.role === 0) { roleScore[4] = 1.0; roleScore[6] = 0.9; roleScore[2] = 0.6; }
  else if (ctx.role === 2) { roleScore[5] = 1.0; roleScore[0] = 0.85; roleScore[3] = 0.6; }
  else if (ctx.role === 1) { roleScore[2] = 1.0; roleScore[3] = 0.95; roleScore[1] = 0.8; }
  else if (ctx.role === 3) { roleScore[1] = 1.0; roleScore[2] = 0.7; }
  else if (ctx.role === 4) { roleScore[0] = 1.0; roleScore[5] = 0.8; }
  const out: number[] = [];
  for (let k = 0; k < AI_INTENT_COUNT; k++) {
    const uSpace = clamp01(fround(nearestTeam / 8));
    let uPressure = clamp01(fround(1 - fround(distBall / 50)));
    if (k === 1) uPressure = clamp01(fround(1 - fround(distBall / 20)));
    else if (k === 5 || k === 3) uPressure = clamp01(fround(distBall / 30));
    else if (k === 4) uPressure = clamp01(fround(0.5 + fround(fround(distBall - 15) / 30)));
    else if (k === 0) uPressure = 0.5;
    const uRole = clamp01(roleScore[k]);
    const uFatigue = stamina;
    /* C: ((wS*uS + wP*uP) + wR*uR) + wF*uF — association matters for parity. */
    let utility = fround(fround(fround(fround(0.3 * uSpace) + fround(0.35 * uPressure)) + fround(0.25 * uRole)) + fround(0.1 * uFatigue));
    utility = clamp01(utility);
    out.push(utility);
  }
  return out;
}

/** ai_select_best port: epsilon ties -> lower index. */
export function aiSelectBest(utilities: number[]): number {
  let best = -1;
  let bestU = -1;
  for (let i = 0; i < utilities.length; i++) {
    if (!Number.isFinite(utilities[i])) continue;
    if (utilities[i] > bestU + 1e-6) { bestU = utilities[i]; best = i; }
  }
  return best;
}

/* ---- registration (module singleton, C-style) ---- */

let regModel: AiMlModel | null = null;
let regMode: AiMlMode = 'rule';

export function configureAiMl(model: AiMlModel | null, mode: AiMlMode): void {
  regModel = model && mode !== 'rule' ? model : null;
  regMode = mode;
}
export function aiMlActive(): boolean {
  return regModel !== null && regMode !== 'rule';
}

/**
 * Mode-aware scoring — port of C ai_score_intents_ex. Returns 7 utilities.
 * With no model registered (or 'rule' mode) this is exactly aiRuleUtilities.
 */
export function aiScoreIntentsEx(model: AiMlModel | null, mode: AiMlMode, ctx: AiFeatCtx): number[] {
  const ruleU = aiRuleUtilities(ctx);
  if (!model || mode === 'rule') return ruleU;
  const f = aiMlFeatures(ctx);
  const utilQ15 = aiMlInfer(model, f);
  const learned = Array.from(utilQ15, (v) => v / 32768);
  const ruleBest = aiSelectBest(ruleU);
  const newBest = aiSelectBest(learned);
  if (mode === 'hybrid' && newBest !== ruleBest) {
    if (learned[newBest] - learned[ruleBest] < AAI_HYBRID_MARGIN) return ruleU;
  }
  return learned;
}

/** Convenience: scorer through the registered model/mode. */
export function scoreRegistered(ctx: AiFeatCtx): number[] {
  return aiScoreIntentsEx(regModel, regMode, ctx);
}
