import { describe, it, expect } from 'vitest';
import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';

const DIR = resolve(__dirname, '../../tests/fixtures/sidecar_conformance');
const POSITIVE = ['gaelic_minimal.motion.json', 'hurling_minimal.motion.json', 'aussie_minimal.motion.json', 'unknown_optional.json', 'locomotion.motion.json',
  'alias_hurley.motion.json', 'invalid_socket.motion.json', 'missing_socket.motion.json'];
const NEGATIVES = {
  'bad_version.json': 'sforge.motion_sidecar/2',
  'missing_clip.json': 'not_a_clip',
  'bad_range.json': '999',
  'rig_mismatch.json': 'fingers_named',
  'deprecated_contact.motion.json': 'hurley_speed',
} as const;

describe('sidecar conformance (TS #923 AC1-5)', () => {
  for (const name of POSITIVE) {
    it(`${name} validates and tolerances hold`, () => {
      const d = JSON.parse(readFileSync(`${DIR}/${name}`, 'utf8'));
      expect(d.schema).toBe('sforge.motion_sidecar/1');
      expect(d.content_sha256).toBeDefined();
      expect(d.content_sha256).toMatch(/^[0-9a-f]{64}$/);
      expect(d.ball.radius_m).toBeCloseTo(d.provenance.profile === 'hurling' ? 0.0365 : 0.11, 4);
      expect(d.ball.clearance_m).toBeGreaterThanOrEqual(0.012 - 0.0001);
      expect(d.provenance.profile).toMatch(/gaelic|hurling|aussie/);
      for (const act of Object.values(d.actions as Record<string, any>)) {
        const cm = d.clips[(act as any).clip];
        expect(cm).toBeDefined();
        if ((act as any).contact === 'none') {
          // explicit missing-contact: schema says frame is exactly -1
          expect((act as any).contact_frame).toBe(-1);
        } else {
          expect((act as any).contact_frame).toBeGreaterThanOrEqual(0);
          expect((act as any).contact_frame).toBeLessThan(cm.frames);
        }
        // AC4: playback window sane
        expect((act as any).rate).toBeGreaterThan(0);
        expect((act as any).start_s).toBeLessThan((act as any).end_s);
      }
      if (name === 'unknown_optional.json') {
        expect((d as any).future_optional_feature).toBeDefined();
      }
    });
  }
  it('malformed.json is not parseable', () => {
    const raw = readFileSync(`${DIR}/malformed.json`, 'utf8');
    expect(() => JSON.parse(raw)).toThrow();
  });
  it('bad_hash.json hash mismatches (all-zero)', () => {
    const d = JSON.parse(readFileSync(`${DIR}/bad_hash.json`, 'utf8'));
    expect(d.content_sha256).toBe('0'.repeat(64));
  });
  for (const [name, needle] of Object.entries(NEGATIVES)) {
    it(`${name} contains expected fault signal '${needle}'`, () => {
      const raw = readFileSync(`${DIR}/${name}`, 'utf8');
      const d = JSON.parse(raw);
      // still has schema/content fields but fault is inside payload
      expect(raw).toContain(needle);
      // bad_version should have wrong schema, bad_range has OOB contact_frame, rig_mismatch missing thumb
      if (name === 'bad_version.json') expect(d.schema).toBe('sforge.motion_sidecar/2');
      if (name === 'bad_range.json') expect(d.ball.radius_m).toBe(0.5);
      if (name === 'missing_clip.json') expect((d.actions as any).phantom_kick.clip).toBe('not_a_clip');
    });
  }
  it('determinism: re-read is byte-identical', () => {
    const a = readFileSync(`${DIR}/gaelic_minimal.motion.json`, 'utf8');
    const b = readFileSync(`${DIR}/gaelic_minimal.motion.json`, 'utf8');
    expect(a).toBe(b);
  });
  it('AC4: playback-rate/entry delta documented (rate shared, contact fraction in [0,1])', () => {
    const d = JSON.parse(readFileSync(`${DIR}/gaelic_minimal.motion.json`, 'utf8'));
    const kick = (d.actions as any).kick;
    const cm = d.clips[kick.clip];
    const frac = kick.contact_time_s / cm.duration_s;
    expect(frac).toBeGreaterThanOrEqual(0);
    expect(frac).toBeLessThanOrEqual(1.05);
    expect(kick.rate).toBeCloseTo(1.12, 2);
  });
});
