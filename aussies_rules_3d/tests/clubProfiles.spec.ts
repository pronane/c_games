import { describe, expect, it } from 'vitest';
import { loadClubProfiles, saveClubProfile, type ClubProfileStorage } from '../src/ui/clubProfiles';
import type { TeamColors } from '../src/ui/ui';

class MemoryStorage implements ClubProfileStorage {
  values = new Map<string, string>();
  getItem(key: string): string | null { return this.values.get(key) ?? null; }
  setItem(key: string, value: string): void { this.values.set(key, value); }
}

const profile: TeamColors = {
  name: 'Harbour Athletic', primary: '#174e80', secondary: '#e6c75a', pattern: 'sash',
};

describe('saved fictional club profiles', () => {
  it('round-trips a custom profile and reloads it for selection', () => {
    const storage = new MemoryStorage();
    expect(saveClubProfile(storage, profile, ['North Harbour'])).toBe(true);
    expect(loadClubProfiles(storage, ['North Harbour'])).toEqual([profile]);
  });

  it('rejects invalid colors, patterns, and colliding names', () => {
    const storage = new MemoryStorage();
    expect(saveClubProfile(storage, { ...profile, primary: 'blue' }, [])).toBe(false);
    expect(saveClubProfile(storage, { ...profile, name: '  Invalid' }, [])).toBe(false);
    expect(saveClubProfile(storage, { ...profile, pattern: 'checker' as TeamColors['pattern'] }, [])).toBe(false);
    expect(saveClubProfile(storage, profile, ['harbour athletic'])).toBe(false);
    expect(saveClubProfile(storage, profile, [])).toBe(true);
    expect(saveClubProfile(storage, { ...profile, name: 'HARBOUR ATHLETIC' }, [])).toBe(false);
  });

  it('ignores malformed persisted data and duplicate or reserved names', () => {
    const storage = new MemoryStorage();
    storage.values.set('aussie-rules.custom-club-profiles.v1', JSON.stringify([
      profile,
      { ...profile, name: 'harbour athletic' },
      { ...profile, name: 'Collides with a preset' },
      { ...profile, pattern: 'zigzag' },
    ]));
    expect(loadClubProfiles(storage, ['Collides with a preset'])).toEqual([profile]);
    storage.values.set('aussie-rules.custom-club-profiles.v1', '{broken');
    expect(loadClubProfiles(storage)).toEqual([]);
  });
});
