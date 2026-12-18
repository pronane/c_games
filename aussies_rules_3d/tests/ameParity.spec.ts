/**
 * #780 slice: TS parity binding against the shared AME fixtures.
 *
 * Consumes `shared/arena_motion/contracts/parity_vectors.json` (#777) — the
 * same fixture file the C probes and the Python ctypes binding are checked
 * against — and asserts the TypeScript motion stack matches the pinned
 * cross-language values. Pure test-side work: no runtime behaviour changes
 * and no production binding/migration path selected (that choice is gated on
 * the #501 architecture and #635 TypeScript-safeguard reconciliation).
 *
 * Covered here: feature layout + versions parity, `buildFeatures` query
 * cases, the negative-ttc clamp divergence contract, and the search-case
 * construction (match + miss sentinel). The contact-deadline and action-time
 * cases are pinned C-side semantics (#692); their TS runtime binding lands
 * with the #780 adoption itself.
 */
import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { describe, expect, it } from 'vitest';

import { MotionDatabase } from '../src/motion/motionDatabase';
import {
  DIMENSIONS,
  NAMES,
  NO_CONTACT,
  SCHEMA_VERSION,
  TRAJECTORY_TIMES,
  matchesLayout,
} from '../src/motion/motionFeatureLayout';
import { buildFeatures } from '../src/motion/motionQuery';

const FIXTURE = JSON.parse(
  readFileSync(resolve(__dirname, '../../shared/arena_motion/contracts/parity_vectors.json'), 'utf8'),
) as {
  contract_version: string;
  feature_layout: { dimensions: number; space: string; trajectory_times_s: number[]; no_contact_sentinel_s: number; names: string[] };
  versions: { ts_database_version: number; ts_feature_schema_version: number };
  query_cases: { id: string; foot: number[]; vx: number; vz: number; yaw_rate: number; desired_vx: number; desired_vz: number; desired_yaw_rate: number; time_to_contact: number; expected: number[] }[];
  negative_ttc_divergence: { time_to_contact: number; ts_clamps_to: number };
  search_case: {
    row1_dim9: number; query_dim9: number; row0_time_s: number; row1_time_s: number;
    expected_match_index: number; expected_clip_id: number; expected_entry_time_s: number;
    ts_miss_sentinel: null;
  };
};

const EPS = 1e-5;

describe('shared AME fixtures vs the TypeScript motion stack (#780)', () => {
  it('feature layout: names, dimensions, trajectory times and the no-contact sentinel match', () => {
    expect(matchesLayout(FIXTURE.feature_layout.names)).toBe(true);
    expect(DIMENSIONS).toBe(FIXTURE.feature_layout.dimensions);
    expect(FIXTURE.feature_layout.space).toBe('facing_root_xz');
    expect([...TRAJECTORY_TIMES]).toEqual(FIXTURE.feature_layout.trajectory_times_s);
    expect(NO_CONTACT).toBe(FIXTURE.feature_layout.no_contact_sentinel_s);
  });

  it('versions: the TS feature schema pin matches the fixture', () => {
    expect(SCHEMA_VERSION).toBe(FIXTURE.versions.ts_feature_schema_version);
  });

  it.each(FIXTURE.query_cases.map((c) => [c.id, c] as const))(
    'query case %s: buildFeatures reproduces the pinned 24-dim vector',
    (_id, c) => {
      const got = buildFeatures(
        Float32Array.from(c.foot), c.vx, c.vz, c.yaw_rate,
        c.desired_vx, c.desired_vz, c.desired_yaw_rate, c.time_to_contact,
      );
      expect(got.length).toBe(DIMENSIONS);
      for (let i = 0; i < DIMENSIONS; i++) {
        expect(Math.abs(got[i] - c.expected[i]),
          `dim ${i} (${NAMES[i]}): got ${got[i]} expected ${c.expected[i]}`).toBeLessThan(EPS);
      }
    },
  );

  it('negative ttc divergence contract: the TS side clamps to the sentinel', () => {
    const got = buildFeatures(new Float32Array(8), 0, 0, 0, 0, 0, 0,
      FIXTURE.negative_ttc_divergence.time_to_contact);
    expect(got[23]).toBe(FIXTURE.negative_ttc_divergence.ts_clamps_to);
    expect(got[23]).toBe(NO_CONTACT);
  });

  it('search case: the pinned rows select the expected entry; a miss is the TS sentinel', () => {
    const s = FIXTURE.search_case;
    const row = (clipId: string, phase: number, dim9: number) => {
      const features = new Array(DIMENSIONS).fill(0);
      features[9] = dim9;
      return { clipId, frameIndex: 0, phase, category: 'Locomotion', ballState: 'None', styleTag: '', features };
    };
    const db = MotionDatabase.parse({
      version: FIXTURE.versions.ts_database_version,
      featureSchemaVersion: FIXTURE.versions.ts_feature_schema_version,
      dimensions: DIMENSIONS,
      space: 'facing_root_xz',
      layout: [...NAMES],
      trajectoryTimes: [...TRAJECTORY_TIMES],
      normalization: { method: 'zscore', mean: new Array(DIMENSIONS).fill(0), stdDev: new Array(DIMENSIONS).fill(1) },
      weights: new Array(DIMENSIONS).fill(1),
      rows: [
        row('0', s.row0_time_s, 0),
        row('1', s.row1_time_s, s.row1_dim9),
      ],
    });
    const queryFeatures = new Float32Array(DIMENSIONS);
    queryFeatures[9] = s.query_dim9;
    const match = db.trySearch({ features: queryFeatures, category: 'Locomotion', ball: 'None', intent: 'move' });
    expect(match).not.toBeNull();
    expect(match!.rowIndex).toBe(s.expected_match_index);
    expect(match!.row.clipId).toBe(String(s.expected_clip_id));
    expect(match!.row.phase).toBeCloseTo(s.expected_entry_time_s, 6);

    const miss = db.trySearch({
      features: queryFeatures, category: 'Locomotion', ball: 'None', intent: 'move',
      forcedClipId: 'no_such_clip',
    });
    expect(miss).toBe(s.ts_miss_sentinel);
  });
});
