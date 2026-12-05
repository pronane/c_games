import { describe, expect, it } from 'vitest';
import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';

interface ProvenanceEntry {
  source: string;
  source_sha256: string;
  meshy_source?: string;
  meshy_source_sha256?: string;
  licence: {
    spdx: string;
    redistribution: string;
  };
  retarget: {
    frames: number;
    common_bones: number;
  };
}

describe('Owned motion provenance & reproducible build guards (#500)', () => {
  const root = resolve(import.meta.dirname, '..');
  const manifest = JSON.parse(
    readFileSync(resolve(root, 'public/assets/afl_motion.json'), 'utf8'),
  ) as { clips: Array<{ id: string }> };
  const provenance = JSON.parse(
    readFileSync(resolve(root, 'public/assets/afl_owned_motion_sources.json'), 'utf8'),
  ) as Record<string, ProvenanceEntry>;

  it('records verified LicenseRef-Owned-Meshy entries and SHA-256 hashes for every owned runtime clip', () => {
    const ownedRuntimeIds = manifest.clips
      .map((c) => c.id)
      .filter((id) => id.startsWith('mz_aussie_'))
      .sort();
    expect(Object.keys(provenance).sort()).toEqual(ownedRuntimeIds);
    expect(ownedRuntimeIds.length).toBe(17);

    for (const id of ownedRuntimeIds) {
      const entry = provenance[id];
      expect(entry.source).toBe(`sprite_forge/motion_library_owned/${id}.json`);
      expect(entry.source_sha256).toMatch(/^[0-9a-f]{64}$/);
      expect(entry.licence.spdx).toBe('LicenseRef-Owned-Meshy');
      expect(entry.licence.redistribution).toBe('yes');
      expect(entry.retarget.frames).toBeGreaterThan(0);
      if (entry.meshy_source) {
        expect(entry.meshy_source_sha256).toMatch(/^[0-9a-f]{64}$/);
      }
    }
  });

  it('gates public/assets overwrites behind --install and validates runtime clips dynamically in LOD tools', () => {
    const installer = readFileSync(resolve(root, 'tools/install_owned_motions.py'), 'utf8');
    expect(installer).toContain('--install');
    expect(installer).toContain('--check');
    expect(installer).toContain('refusing to overwrite shipped GLB without --install');

    const lodBaker = readFileSync(resolve(root, 'tools/build_afl_lods.py'), 'utf8');
    expect(lodBaker).toContain('verify_lod_clips');
    expect(lodBaker).toContain('afl_motion.json');
    expect(lodBaker).not.toMatch(/==\s*32\b/);

    const abReport = readFileSync(resolve(root, 'tools/ab_report.py'), 'utf8');
    expect(abReport).toContain('afl_motion.json');
    expect(abReport).not.toMatch(/==\s*32\b/);
  });
});
