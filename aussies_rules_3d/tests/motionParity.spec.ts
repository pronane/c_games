/**
 * Parity + robustness suite for the TS port of the Arena Motion Engine.
 *
 * There is no .NET runtime in this environment, so C#-vs-TS execution parity
 * cannot be run here; instead the search is verified against an independent
 * brute-force reference inside this file, and the query builder/normalisation
 * are pinned with hand-computed golden values. The port was line-by-line from
 * arena-fc Scripts/Core/Animation/; arena-fc CI remains the semantic gate for
 * the C# side.
 */
import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import * as THREE from 'three';
import { describe, expect, it } from 'vitest';
import {
  MotionDatabase,
  MotionFormatError,
  buildFeatures,
  initialPhase,
  groupWeights,
  NO_CONTACT,
  parseClipManifest,
} from '../src/motion';
import { smoothToward, solveTwoBoneIK } from '../src/motion/legIk';
import { DIMENSIONS, NAMES, SCHEMA_VERSION, TIME_TO_CONTACT, TRAJECTORY_TIMES } from '../src/motion/motionFeatureLayout';

const PARITY_VECTORS = JSON.parse(
  readFileSync(resolve(__dirname, '../../shared/arena_motion/contracts/parity_vectors.json'), 'utf8'),
);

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
    normalization: {
      method: 'zscore',
      mean: new Array(DIMENSIONS).fill(0),
      stdDev: new Array(DIMENSIONS).fill(1),
    },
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

describe('query builder (hand-computed)', () => {
  it('builds the damped-pursuit trajectory', () => {
    const zero = new Float32Array(8);
    const f = buildFeatures(zero, 0, 4, 0, 0, 0, 0, NO_CONTACT);
    // desired = 0, current = (0,4): traj1 = 0*t + (4-0)*(1-e^{-4t})*0.25
    const t2 = 0.4;
    const expected = 4 * (1 - Math.exp(-4 * t2)) * 0.25;
    expect(f[12 + 2]).toBeCloseTo(expected, 5); // traj_pos_1_z
    expect(f[TIME_TO_CONTACT]).toBe(NO_CONTACT);
    expect(f.length).toBe(DIMENSIONS);
  });

  it('places yaw sine/cosine in the facing dims', () => {
    const zero = new Float32Array(8);
    const f = buildFeatures(zero, 0, 1, 0, 0, 1, 0.5, NO_CONTACT);
    // yaw = desiredYawRate * t ; t = .2/.4/.6
    expect(f[17]).toBeCloseTo(Math.sin(0.5 * 0.2), 6);
    expect(f[18]).toBeCloseTo(Math.cos(0.5 * 0.2), 6);
    expect(f[21]).toBeCloseTo(Math.sin(0.5 * 0.6), 6);
    expect(f[22]).toBeCloseTo(Math.cos(0.5 * 0.6), 6);
  });

  it('clamps time_to_contact into [0, NO_CONTACT] and rejects NaN inputs', () => {
    const zero = new Float32Array(8);
    const f = buildFeatures(zero, 0, 0, 0, 0, 0, 0, 99);
    expect(f[TIME_TO_CONTACT]).toBe(NO_CONTACT);
    expect(() => buildFeatures(zero, NaN, 0, 0, 0, 0, 0)).toThrow(MotionFormatError);
  });
});

describe('database search (independent brute force reference)', () => {
  const rows = [
    row('aaa_run', 0, 0.0, 'Locomotion', 'None', new Array(DIMENSIONS).fill(0)),
    row('bbb_jog', 0, 0.0, 'Locomotion', 'None', (() => { const a = new Array(DIMENSIONS).fill(0); a[9] = 3; return a; })()),
    row('ccc_idle', 0, 0.0, 'Idle', 'None', (() => { const a = new Array(DIMENSIONS).fill(0); a[9] = 6; return a; })()),
  ];
  const db = MotionDatabase.parse(makeDb(rows));

  it('matches the closest row by weighted squared z-error', () => {
    const features = new Float32Array(DIMENSIONS);
    features[9] = 2.8; // much nearer the jog row than the run row
    const match = db.trySearch({ features, category: 'Locomotion', ball: 'None', intent: 'move' });
    expect(match).not.toBeNull();
    expect(match!.row.clipId).toBe('bbb_jog');
    // reference: argmin over eligible rows of sum w_d * (q - r)^2  (mean 0, std 1 here)
    const weights = groupWeights();
    const costOf = (r: Float32Array) => weights.reduce((acc, w, d) => acc + w * (features[d] - r[d]) ** 2, 0);
    const costs = rows.map((r) => costOf(Float32Array.from((r as { features: number[] }).features)));
    expect(match!.cost).toBeCloseTo(Math.min(...costs), 4);
  });

  it('applies the current-clip switch penalty', () => {
    const features = new Float32Array(DIMENSIONS);
    features[9] = 2.9; // near bbb_jog, far from aaa_run
    const same = db.trySearch({ features, category: 'Locomotion', ball: 'None', intent: 'move',
      currentClipId: 'aaa_run', currentPhase: 0, switchPenalty: 0.08, temporalPenalty: 0.12 });
    expect(same!.row.clipId).toBe('bbb_jog');
    // with a huge switch penalty the incumbent wins instead
    const sticky = db.trySearch({ features, category: 'Locomotion', ball: 'None', intent: 'move',
      currentClipId: 'aaa_run', currentPhase: 0, switchPenalty: 1000, temporalPenalty: 0.12 });
    expect(sticky!.row.clipId).toBe('aaa_run');
  });

  it('refuses the locomotion table for a non-locomotion intent', () => {
    const features = new Float32Array(DIMENSIONS);
    const match = db.trySearch({ features, category: 'Locomotion', ball: 'None', intent: 'action' });
    expect(match).toBeNull();
  });

  it('one-shot action search ignores dedicated rows and other categories', () => {
    const actionRows = [
      row('kick_a', 0, 0, 'Kick', 'Possessed', new Array(DIMENSIONS).fill(0)),
      { clipId: 'kick_b', frameIndex: 0, phase: 0, category: 'Kick', ballState: 'Possessed', styleTag: 'dedicated',
        features: new Array(DIMENSIONS).fill(0) },
      row('run_x', 0, 0, 'Locomotion', 'None', new Array(DIMENSIONS).fill(0)),
    ];
    const adb = MotionDatabase.parse(makeDb(actionRows));
    const match = adb.trySearch({ features: new Float32Array(DIMENSIONS), category: 'Kick', ball: 'Possessed', intent: 'action' });
    expect(match!.row.clipId).toBe('kick_a');
  });

  it('forced-clip search considers only that clip', () => {
    const features = new Float32Array(DIMENSIONS);
    const match = db.trySearch({ features, category: 'Kick', ball: 'None', intent: 'action', forcedClipId: 'ccc_idle' });
    expect(match!.row.clipId).toBe('ccc_idle');
  });

  it('rejects malformed databases', () => {
    expect(() => MotionDatabase.parse(makeDb([]))).toThrow(MotionFormatError);
    expect(() => MotionDatabase.parse({ ...makeDb([row('a', 0, 0)]) as object, version: 3 })).toThrow(MotionFormatError);
    const dup = [row('dup', 0, 0), row('dup', 0, 0.5)];
    expect(() => MotionDatabase.parse(makeDb(dup))).toThrow(MotionFormatError);
  });
});

describe('misc engine contracts', () => {
  it('staggers phases deterministically by player index', () => {
    expect(initialPhase(0)).toBe(initialPhase(0));
    expect(initialPhase(0)).not.toBe(initialPhase(1));
    expect(initialPhase(3)).toBeGreaterThanOrEqual(0);
    expect(initialPhase(3)).toBeLessThan(1);
  });

  it('weights match the documented contract', () => {
    const w = groupWeights();
    expect(w[4]).toBe(1.3);
    expect(w[9]).toBe(0.8);
    expect(w[10]).toBe(0.7);
    expect(w[11]).toBe(1.5);
    expect(w[17]).toBe(1.2);
    expect(w[TIME_TO_CONTACT]).toBe(12.0);
  });
});

describe('shared cross-language parity vectors', () => {
  it('matches feature layout, weights, horizons, and schema version boundaries', () => {
    expect(DIMENSIONS).toBe(PARITY_VECTORS.feature_layout.dimensions);
    expect(NO_CONTACT).toBe(PARITY_VECTORS.feature_layout.no_contact_sentinel_s);
    expect(Array.from(TRAJECTORY_TIMES)).toEqual(PARITY_VECTORS.feature_layout.trajectory_times_s);
    expect(Array.from(NAMES)).toEqual(PARITY_VECTORS.feature_layout.names);
    expect(Array.from(groupWeights())).toEqual(PARITY_VECTORS.feature_layout.weights);
    expect(SCHEMA_VERSION).toBe(PARITY_VECTORS.versions.ts_feature_schema_version);
  });

  it('reproduces every shared buildFeatures vector and documented negative-ttc clamp', () => {
    for (const c of PARITY_VECTORS.query_cases) {
      const f = buildFeatures(
        Float32Array.from(c.foot),
        c.vx, c.vz, c.yaw_rate,
        c.desired_vx, c.desired_vz, c.desired_yaw_rate,
        c.time_to_contact,
      );
      expect(f).toHaveLength(DIMENSIONS);
      f.forEach((v, idx) => expect(Math.abs(v - c.expected[idx])).toBeLessThan(1e-5));
    }

    const neg = buildFeatures(
      new Float32Array(8),
      0, 0, 0, 0, 0, 0,
      PARITY_VECTORS.negative_ttc_divergence.time_to_contact,
    );
    expect(neg[TIME_TO_CONTACT]).toBe(PARITY_VECTORS.negative_ttc_divergence.ts_clamps_to);
  });

  it('matches smoothToward and solveTwoBoneIK reference outputs', () => {
    const { approach, negative_dt_guard } = PARITY_VECTORS.smooth_cases;
    expect(smoothToward(approach.current, approach.target, approach.dt, approach.response))
      .toBeCloseTo(approach.expected, 5);
    expect(smoothToward(negative_dt_guard.current, negative_dt_guard.target, negative_dt_guard.dt, negative_dt_guard.response))
      .toBeCloseTo(negative_dt_guard.expected, 6);

    const ik = PARITY_VECTORS.two_bone_ik_case;
    const hip = new THREE.Vector3(...ik.root);
    const calf = new THREE.Vector3(...ik.initial_mid);
    const foot = new THREE.Vector3(...ik.initial_end);
    const target = new THREE.Vector3(...ik.target);
    const forward = new THREE.Vector3(0, 0, 1);
    solveTwoBoneIK(hip, calf, foot, target, forward);
    expect(calf.x).toBeCloseTo(ik.expected_mid[0], 5);
    expect(calf.y).toBeCloseTo(ik.expected_mid[1], 5);
    expect(calf.z).toBeCloseTo(ik.expected_mid[2], 5);
    expect(foot.x).toBeCloseTo(ik.expected_end[0], 5);
    expect(foot.y).toBeCloseTo(ik.expected_end[1], 5);
    expect(foot.z).toBeCloseTo(ik.expected_end[2], 5);
  });

  it('rejects unknown clip categories, ball states, and manifest versions cleanly', () => {
    expect(() => parseClipManifest({
      version: 99,
      clips: [],
    })).toThrow(MotionFormatError);
    expect(() => parseClipManifest({
      version: 1,
      clips: [{
        id: 'bad', file: 'bad.glb', category: 'UnknownSportAction',
        duration: 1, loop: true, ball: 'None',
        contactFraction: -1, transitionEndFraction: 0.9, styleTag: '',
      }],
    })).toThrow(MotionFormatError);
  });
});

// Opt-in native probe: npm test remains usable without a C toolchain.
it.skipIf(!process.env.MOTION_CONTRACT_PROBE)('conforms to the native query, search, smooth, and IK contract subset', async () => {
  const { execFileSync } = await import('node:child_process');
  const probe = JSON.parse(execFileSync(process.env.MOTION_CONTRACT_PROBE!, { encoding: 'utf8' }));
  expect(probe.api_version).toBe(PARITY_VECTORS.versions.c_api_version);
  expect(probe.feature_schema_version).toBe(PARITY_VECTORS.versions.c_feature_schema_version);
  expect(probe.dimensions).toBe(DIMENSIONS);
  expect(probe.no_contact).toBe(NO_CONTACT);
  expect(probe.stats).toEqual({ count: 2, ready: 1 });

  const c0 = PARITY_VECTORS.query_cases[0];
  const f0 = buildFeatures(
    Float32Array.from(c0.foot),
    c0.vx, c0.vz, c0.yaw_rate,
    c0.desired_vx, c0.desired_vz, c0.desired_yaw_rate,
    c0.time_to_contact,
  );
  expect(probe.features).toHaveLength(DIMENSIONS);
  f0.forEach((value, i) => expect(Math.abs(value - probe.features[i])).toBeLessThan(1e-5));

  const c1 = PARITY_VECTORS.query_cases[1];
  const f1 = buildFeatures(
    Float32Array.from(c1.foot),
    c1.vx, c1.vz, c1.yaw_rate,
    c1.desired_vx, c1.desired_vz, c1.desired_yaw_rate,
    c1.time_to_contact,
  );
  f1.forEach((value, i) => expect(Math.abs(value - probe.clamped_features[i])).toBeLessThan(1e-5));

  const c2 = PARITY_VECTORS.query_cases[2];
  const f2 = buildFeatures(
    Float32Array.from(c2.foot),
    c2.vx, c2.vz, c2.yaw_rate,
    c2.desired_vx, c2.desired_vz, c2.desired_yaw_rate,
    c2.time_to_contact,
  );
  f2.forEach((value, i) => expect(Math.abs(value - probe.zero_ttc_features[i])).toBeLessThan(1e-5));

  expect(probe.neg_ttc_ok).toBe(PARITY_VECTORS.negative_ttc_divergence.c_returns_ok);

  const next = Array(DIMENSIONS).fill(0);
  next[9] = PARITY_VECTORS.search_case.row1_dim9;
  const db = MotionDatabase.parse(makeDb([row('0', 0, 0), row('1', 0, 0, 'Locomotion', 'None', next)]));
  const features = new Float32Array(DIMENSIONS);
  features[9] = PARITY_VECTORS.search_case.query_dim9;
  expect(probe.match).toBe(PARITY_VECTORS.search_case.expected_match_index);
  expect(db.trySearch({ features, category: 'Locomotion', ball: 'None', intent: 'move' })?.row.clipId).toBe(String(probe.match));
  expect(probe.miss).toBe(PARITY_VECTORS.search_case.c_miss_sentinel);
  expect(db.trySearch({ features, category: 'Idle', ball: 'None', intent: 'move' })).toBeNull();

  expect(probe.contact).toBeCloseTo(PARITY_VECTORS.action_time_cases.valid.expected_clip_time, 6);
  expect(probe.invalid_contact).toBe(-1);

  const { approach, negative_dt_guard } = PARITY_VECTORS.smooth_cases;
  expect(probe.smooth_step).toBeCloseTo(
    smoothToward(approach.current, approach.target, approach.dt, approach.response),
    5,
  );
  expect(probe.smooth_guard).toBeCloseTo(
    smoothToward(negative_dt_guard.current, negative_dt_guard.target, negative_dt_guard.dt, negative_dt_guard.response),
    5,
  );

  const ik = PARITY_VECTORS.two_bone_ik_case;
  const hip = new THREE.Vector3(...ik.root);
  const calf = new THREE.Vector3(...ik.initial_mid);
  const foot = new THREE.Vector3(...ik.initial_end);
  solveTwoBoneIK(hip, calf, foot, new THREE.Vector3(...ik.target), new THREE.Vector3(0, 0, 1));
  expect(probe.ik_mid[0]).toBeCloseTo(calf.x, 5);
  expect(probe.ik_mid[1]).toBeCloseTo(calf.y, 5);
  expect(probe.ik_mid[2]).toBeCloseTo(calf.z, 5);
  expect(probe.ik_end[0]).toBeCloseTo(foot.x, 5);
  expect(probe.ik_end[1]).toBeCloseTo(foot.y, 5);
  expect(probe.ik_end[2]).toBeCloseTo(foot.z, 5);
});
