/**
 * #831 learned transition scorer (Aussie Rules TS engine) contract tests.
 *
 * Pins: the `.amlm` loader + licence gate (mirroring the C `am_match_load`),
 * the exact Mahalanobis cost semantics of `am_match_cost`, the fallback
 * contract (no model = database search identical in every mode), hybrid
 * top-8 semantics, and deterministic repeat-query selection.
 */
import { createHash } from 'node:crypto';
import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { describe, expect, it } from 'vitest';
import {
  MotionDatabase,
  MotionFormatError,
  parseLearnedModel,
  learnedCost,
  type LearnedModel,
  type MatchMode,
} from '../src/motion';
import { parseMatchModeFlag } from '../src/render/motionBinding';
import { DIMENSIONS, groupWeights } from '../src/motion/motionFeatureLayout';

const MODEL_BYTES = readFileSync(resolve(__dirname, '../public/assets/gait_v1.amlm'));
const PINNED_MODEL_SHA = 'ba76fb7298ca7089321df0885766847404e2e3c435f33c2283b1e37144024a14';

function makeDb(rows: unknown[]): unknown {
  return {
    version: 2,
    featureSchemaVersion: 2,
    dimensions: DIMENSIONS,
    layout: [
      'foot_l_pos_x', 'foot_l_pos_z', 'foot_r_pos_x', 'foot_r_pos_z',
      'foot_l_vel_x', 'foot_l_vel_z', 'foot_r_vel_x', 'foot_r_vel_z',
      'root_vel_x', 'root_vel_z', 'yaw_rate',
      'traj_pos_0_x', 'traj_pos_0_z', 'traj_pos_1_x', 'traj_pos_1_z',
      'traj_pos_2_x', 'traj_pos_2_z',
      'traj_dir_0_x', 'traj_dir_0_z', 'traj_dir_1_x', 'traj_dir_1_z',
      'traj_dir_2_x', 'traj_dir_2_z',
      'time_to_contact',
    ],
    trajectoryTimes: [0.2, 0.4, 0.6],
    space: 'facing_root_xz',
    normalization: { method: 'zscore', mean: new Array(DIMENSIONS).fill(0), stdDev: new Array(DIMENSIONS).fill(1) },
    weights: groupWeights(),
    rows,
  };
}

function row(clipId: string, frameIndex: number, phase: number, category = 'Locomotion',
  ballState = 'None', features?: number[]): unknown {
  return {
    clipId, frameIndex, phase, category, ballState, styleTag: '',
    features: features ?? new Array(DIMENSIONS).fill(0),
  };
}

function featuresAt(index: number, value: number): number[] {
  const a = new Array(DIMENSIONS).fill(0);
  a[index] = value;
  return a;
}

/** Hand-built model: cost = d_0² + 4·d_9² (L diag: 2^16 at 0, 2^17 at 9). */
function toyModel(): LearnedModel {
  const L = new Int32Array(DIMENSIONS * DIMENSIONS);
  L[0] = 1 << 16;
  L[9 * DIMENSIONS + 9] = 2 << 16;
  return {
    dims: DIMENSIONS,
    inScaleQ16: new Int32Array(DIMENSIONS).fill(65536),
    L,
    weightsSha256: new Uint8Array(32),
    trainer: 'tests',
    trainingData: 'synthetic',
    trainingLicence: 'CLEARED:synthetic',
    createdUtc: '2026-01-01T00:00:00Z',
  };
}

describe('.amlm loader (shared model)', () => {
  it('parses the shipped gait_v1.amlm with intact provenance', () => {
    expect(createHash('sha256').update(MODEL_BYTES).digest('hex')).toBe(PINNED_MODEL_SHA);
    const m = parseLearnedModel(MODEL_BYTES);
    expect(m.dims).toBe(DIMENSIONS);
    expect(m.trainingLicence.startsWith('CLEARED:')).toBe(true);
    expect(m.trainer.length).toBeGreaterThan(0);
    expect(m.inScaleQ16.every((s) => s > 0)).toBe(true);
    expect(m.L.length).toBe(DIMENSIONS * DIMENSIONS);
    expect(m.createdUtc.length).toBeGreaterThan(0);
  });
});

describe('.amlm licence + format gates', () => {
  const corrupt = (mutate: (b: Buffer) => void): MotionFormatError | null => {
    const b = Buffer.from(MODEL_BYTES);
    mutate(b);
    try {
      parseLearnedModel(b);
      return null;
    } catch (e) {
      return e as MotionFormatError;
    }
  };

  it('rejects a bad magic, version, dims or truncation', () => {
    expect(corrupt((b) => b.writeUInt32LE(0xdeadbeef, 0))).toBeInstanceOf(MotionFormatError);
    expect(corrupt((b) => b.writeUInt32LE(2, 4))).toBeInstanceOf(MotionFormatError);
    expect(corrupt((b) => b.writeUInt32LE(23, 8))).toBeInstanceOf(MotionFormatError);
    expect(() => parseLearnedModel(MODEL_BYTES.subarray(0, 100))).toThrow(MotionFormatError);
  });

  it('rejects a non-positive input scale', () => {
    expect(corrupt((b) => b.writeInt32LE(0, 16))).toBeInstanceOf(MotionFormatError);
    expect(corrupt((b) => b.writeInt32LE(-5, 20))).toBeInstanceOf(MotionFormatError);
  });

  it('refuses a model without a cleared licence or trainer', () => {
    /* provenance record: after header(16) + scales(96) + L(2304) + sha(32) */
    const licenceOff = 16 + DIMENSIONS * 4 + DIMENSIONS * DIMENSIONS * 4 + 32 + 64 + 256;
    expect(corrupt((b) => b.write('PROPRIETARY:nope\0', licenceOff, 'latin1'))).toBeInstanceOf(MotionFormatError);
    const trainerOff = 16 + DIMENSIONS * 4 + DIMENSIONS * DIMENSIONS * 4 + 32;
    expect(corrupt((b) => b.write('\0', trainerOff, 'latin1'))).toBeInstanceOf(MotionFormatError);
  });
});

describe('learnedCost (am_match_cost semantics)', () => {
  it('matches hand-computed Mahalanobis cost with lround + Q15 floor-shift', () => {
    const model = toyModel();
    const q = new Float32Array(DIMENSIONS);
    const r = new Float32Array(DIMENSIONS);
    r[0] = 1.4;   /* d0 = lround(-1.4) = -1 -> y0 = -1 -> 1 */
    r[9] = 2.5;   /* d9 = lround(-2.5) = -3 (half away from zero) -> y9 = -6 -> 36 */
    expect(learnedCost(model, q, r)).toBe(1 + 36);
  });

  it('floors negative partial sums like an arithmetic >> 16', () => {
    const model = toyModel();
    model.L[DIMENSIONS + 0] = 1 << 15; /* L[1,0] = 0.5 in Q15 */
    const q = new Float32Array(DIMENSIONS);
    const r = new Float32Array(DIMENSIONS);
    r[0] = -1; /* d0 = +1 */
    r[9] = 1;  /* d9 = -1 -> y9 = -2 -> 4 */
    /* y0 = floor((1<<16)*1/65536) = 1 -> 1
     * y1 = floor((1<<15)*1/65536) = floor(0.5) = 0 -> 0 */
    expect(learnedCost(model, q, r)).toBe(1 + 4);
    /* negative half: d0 = -1 gives y1 = floor((1<<15)*-1/65536) = floor(-0.5) = -1 */
    r[0] = 1;
    expect(learnedCost(model, q, r)).toBe(1 + 1 + 4);
  });

  it('returns the cost cap for non-finite queries', () => {
    const model = toyModel();
    const q = new Float32Array(DIMENSIONS);
    q[3] = NaN;
    expect(learnedCost(model, q, new Float32Array(DIMENSIONS))).toBe(2 ** 62);
  });
});

describe('fallback contract (no model = database search)', () => {
  const rows = [
    row('aaa_run', 0, 0.0, 'Locomotion', 'None', featuresAt(9, 1)),
    row('bbb_jog', 0, 0.0, 'Locomotion', 'None', featuresAt(9, 2)),
    row('ccc_idle', 0, 0.0, 'Locomotion', 'None', featuresAt(9, 4)),
  ];
  const query = {
    features: new Float32Array(DIMENSIONS),
    category: 'Locomotion' as const,
    ball: 'None' as const,
    intent: 'move' as const,
  };

  it('selects identical rows and costs in every mode with no model', () => {
    const db = MotionDatabase.parse(makeDb(rows));
    const modes: MatchMode[] = ['database', 'learned', 'hybrid'];
    const results = modes.map((mode) => {
      db.setLearnedMatcher(null, mode);
      expect(db.matcherMode).toBe('database');
      return db.trySearch(query);
    });
    const base = results[0];
    expect(base).not.toBeNull();
    for (const r of results) {
      expect(r?.rowIndex).toBe(base?.rowIndex);
      expect(r?.cost).toBe(base?.cost);
    }
  });

  it('keeps action-entry searches on database costs even with a model', () => {
    const actionRows = [
      row('kick_a', 0, 0.0, 'Kick', 'None', featuresAt(0, 1)),
      row('kick_b', 0, 0.0, 'Kick', 'None', featuresAt(0, 2)),
    ];
    const db = MotionDatabase.parse(makeDb(actionRows));
    const q = {
      features: new Float32Array(DIMENSIONS),
      category: 'Kick' as const,
      ball: 'None' as const,
      intent: 'action' as const,
    };
    const before = db.trySearch(q);
    db.setLearnedMatcher(toyModel(), 'learned');
    const after = db.trySearch(q);
    expect(after?.rowIndex).toBe(before?.rowIndex);
    expect(after?.cost).toBe(before?.cost);
  });
});

describe('learned + hybrid selection', () => {
  /* db metric (weights): dim0 w=1, dim9 w=0.8. Learned toy model: cost = d0² + 4·d9².
   * A differs in dim0 (db 1.0, learned 1) vs B differs in dim9 (db 0.8, learned 4):
   * database picks B, learned picks A. */
  const rowsAB = [
    row('aaa_A', 0, 0.0, 'Locomotion', 'None', featuresAt(0, 1)),
    row('zzz_B', 0, 0.0, 'Locomotion', 'None', featuresAt(9, 1)),
  ];
  const query = {
    features: new Float32Array(DIMENSIONS),
    category: 'Locomotion' as const,
    ball: 'None' as const,
    intent: 'move' as const,
  };

  it('learned diverges from database exactly where the metric differs', () => {
    const db = MotionDatabase.parse(makeDb(rowsAB));
    db.setLearnedMatcher(null, 'database');
    expect(db.trySearch(query)?.row.clipId).toBe('zzz_B');
    db.setLearnedMatcher(toyModel(), 'learned');
    expect(db.trySearch(query)?.row.clipId).toBe('aaa_A');
  });

  it('hybrid equals full learned when all candidates fit in the top 8', () => {
    const db = MotionDatabase.parse(makeDb(rowsAB));
    db.setLearnedMatcher(toyModel(), 'learned');
    const full = db.trySearch(query);
    db.setLearnedMatcher(toyModel(), 'hybrid');
    const hybrid = db.trySearch(query);
    expect(hybrid?.rowIndex).toBe(full?.rowIndex);
    expect(hybrid?.cost).toBe(full?.cost);
  });

  it('hybrid only ranges over the database top 8', () => {
    /* 8 fillers: dim0 = 0.9 -> db cost 0.81, between B (0.8) and A (1.0).
     * top-8 = B + 7 fillers; A falls out, so hybrid cannot pick A even though
     * full learned would. */
    const fillers = Array.from({ length: 8 }, (_, i) =>
      row(`mmm_fill${i}`, 0, 0.0, 'Locomotion', 'None', featuresAt(0, 0.9)));
    const db = MotionDatabase.parse(makeDb([...rowsAB, ...fillers]));
    db.setLearnedMatcher(toyModel(), 'learned');
    expect(db.trySearch(query)?.row.clipId).toBe('aaa_A');
    db.setLearnedMatcher(toyModel(), 'hybrid');
    const hybrid = db.trySearch(query);
    expect(hybrid?.row.clipId).not.toBe('aaa_A');
    expect(hybrid?.row.clipId.startsWith('mmm_fill')).toBe(true);
  });

  it('is deterministic across repeated queries (bit-identical costs)', () => {
    const db = MotionDatabase.parse(makeDb([...rowsAB]));
    db.setLearnedMatcher(toyModel(), 'learned');
    const a = db.trySearch(query);
    const b = db.trySearch(query);
    expect(b?.rowIndex).toBe(a?.rowIndex);
    expect(b?.cost).toBe(a?.cost);
  });
});

describe('parseMatchModeFlag', () => {
  it('reads matchmode=learned|hybrid and defaults to database', () => {
    expect(parseMatchModeFlag('?matchmode=learned')).toBe('learned');
    expect(parseMatchModeFlag('?matchmode=hybrid')).toBe('hybrid');
    expect(parseMatchModeFlag('')).toBe('database');
    expect(parseMatchModeFlag('?matchmode=bogus')).toBe('database');
    expect(parseMatchModeFlag('?plantik=1')).toBe('database');
    expect(parseMatchModeFlag('not a search string')).toBe('database');
  });
});
