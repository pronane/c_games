import { describe, it, expect } from 'vitest';
import { readFileSync } from 'node:fs';
import { OWNED_MOVES, ownedClip } from '../src/motion/ownedClips';
import { parseClipManifest, MotionDatabase } from '../src/motion';

const read = (name: string) => JSON.parse(readFileSync(new URL(`../public/assets/${name}`, import.meta.url), 'utf8'));
const manifest = parseClipManifest(read('afl_motion.json'));
const ids = new Set(manifest.map(c => c.id));

describe('owned Aussie motions', () => {
  it('ships all 17, retaining the original 32 clips', () => {
    expect(OWNED_MOVES).toHaveLength(17);
    expect(manifest).toHaveLength(49);
    const data = readFileSync(new URL('../public/assets/gaelic_player.glb', import.meta.url));
    const glb = JSON.parse(data.subarray(20, 20 + data.readUInt32LE(12)).toString());
    const animations = new Set(glb.animations.map((a: {name: string}) => a.name));
    for (const move of OWNED_MOVES) {
      const id = `mz_aussie_${move}`;
      expect(ids.has(id)).toBe(true);
      expect(animations.has(id)).toBe(true);
      const clip = manifest.find(c => c.id === id)!;
      expect(clip.tags).toContain('dedicated');
      expect(clip.contactFraction).toBe(-1); // no invented contact annotations
      expect(read('afl_owned_motion_sources.json')[id].licence.redistribution).toBe('yes');
    }
  });
  it('routes existing actions to owned clips with legacy fallback', () => {
    for (const [old, move] of Object.entries({ drop_kick: 'set_shot', kick_run: 'drop_punt',
      hand_pass: 'handball', catch: 'mark', tackle_reach: 'tackle', knocked_down: 'fall' })) {
      expect(ownedClip(old, ids)).toBe(`mz_aussie_${move}`);
      expect(ownedClip(old, new Set())).toBe(old);
    }
    for (const move of OWNED_MOVES) expect(ownedClip(move, ids)).toBe(`mz_aussie_${move}`);
  });
  it('has dedicated feature entries for every clip, not generic action candidates', () => {
    const db = MotionDatabase.parse(read('afl_motion_features.json'));
    for (const move of OWNED_MOVES) {
      const rows = db.rows.filter(r => r.clipId === `mz_aussie_${move}`);
      expect(rows.length).toBeGreaterThan(0);
      expect(rows.every(r => r.styleTag === 'dedicated')).toBe(true);
    }
  });
});
