import { describe, it, expect } from 'vitest';
import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';

const DIR = resolve(__dirname, '../../tests/fixtures/sidecar_conformance');
const POSITIVE = ['gaelic_minimal.motion.json', 'hurling_minimal.motion.json', 'aussie_minimal.motion.json'];

describe('sidecar conformance (TS #923)', () => {
  for (const name of POSITIVE) {
    it(`${name} validates and tolerances hold`, () => {
      const d = JSON.parse(readFileSync(`${DIR}/${name}`, 'utf8'));
      expect(d.schema).toBe('sforge.motion_sidecar/1');
      expect(d.content_sha256).toBeDefined();
      expect(d.ball.radius_m).toBeCloseTo(name.includes('hurling') ? 0.0365 : 0.11, 4);
      expect(d.provenance.profile).toMatch(/gaelic|hurling|aussie/);
      for (const act of Object.values(d.actions as Record<string, any>)) {
        const cm = d.clips[(act as any).clip];
        expect((act as any).contact_frame).toBeLessThan(cm.frames);
      }
    });
  }
  it('malformed.json is not parseable', () => {
    const raw = readFileSync(`${DIR}/malformed.json`, 'utf8');
    expect(() => JSON.parse(raw)).toThrow();
  });
  it('bad_hash.json hash mismatches', () => {
    const d = JSON.parse(readFileSync(`${DIR}/bad_hash.json`, 'utf8'));
    expect(d.content_sha256).toBe('0'.repeat(64));
  });
});
