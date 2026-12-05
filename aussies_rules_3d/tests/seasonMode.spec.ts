import { describe, it, expect } from 'vitest';
import {
  SEASON_SAVE_VERSION,
  addCustomClubToSeason,
  computeLadder,
  createFictionalClub,
  createSeason,
  deserializeSeason,
  ladderPercentage,
  nextUserFixture,
  recordSeasonMatch,
  serializeSeason,
} from '../src/modes/season';
import { patternGeometry } from '../src/render/guernsey';

describe('Season, Finals, Creation Suite & Save/Load (#697)', () => {
  it('simulates a full fictional premiership season + Top-4 finals to a deterministic champion', () => {
    const s1 = createSeason({ mode: 'league', seed: 99, userClubId: 'seagulls' });
    const s2 = createSeason({ mode: 'league', seed: 99, userClubId: 'seagulls' });

    for (const s of [s1, s2]) {
      let guard = 0;
      while (!s.championId && guard++ < 24) {
        const fx = nextUserFixture(s);
        expect(fx).not.toBeNull();
        const userIsHome = fx!.homeId === s.userClubId;
        recordSeasonMatch(s, fx!.id, userIsHome ? 14 : 9, 8, userIsHome ? 9 : 14, 7);
      }
      expect(s.championId).toBe(s.userClubId);
      expect(s.career.premierships).toBe(1);
    }

    expect(serializeSeason(s1)).toBe(serializeSeason(s2));
    const ladder = computeLadder(s1);
    expect(ladder).toHaveLength(8);
    expect(ladder[0].premiershipPoints).toBeGreaterThanOrEqual(ladder[ladder.length - 1].premiershipPoints);
    expect(ladderPercentage(ladder[0])).toBeGreaterThan(0);
  });

  it('supports knock-out tournament structure', () => {
    const ko = createSeason({ mode: 'knockout', seed: 42, userClubId: 'stars' });
    let steps = 0;
    while (!ko.championId && steps++ < 10) {
      const fx = nextUserFixture(ko);
      if (!fx) break;
      const userHome = fx.homeId === ko.userClubId;
      recordSeasonMatch(ko, fx.id, userHome ? 15 : 8, 6, userHome ? 8 : 15, 5);
    }
    expect(ko.championId).toBe('stars');
  });

  it('creates fictional clubs compatible with guernsey patterns and round-trips versioned saves', () => {
    const custom = createFictionalClub({
      name: 'Gippsland Gulls',
      shortName: 'GPG',
      primary: '#114422',
      secondary: '#f5d033',
      pattern: 'sash',
    });
    expect(patternGeometry(custom.pattern, 512, 512).kind).toBe('sash');
    const season = addCustomClubToSeason(createSeason({ seed: 7 }), custom, 0);
    expect(season.userClubId).toBe(custom.id);
    expect(season.clubs[0].name).toBe('Gippsland Gulls');

    const raw = serializeSeason(season);
    const loaded = deserializeSeason(raw);
    expect(loaded).not.toBeNull();
    expect(loaded!.version).toBe(SEASON_SAVE_VERSION);
    expect(loaded!.clubs[0].shortName).toBe('GPG');

    // Reject corrupt or wrong-version save payloads safely.
    const badVersion = JSON.stringify({ ...season, version: 999 });
    expect(deserializeSeason(badVersion)).toBeNull();
    expect(deserializeSeason('{corrupt')).toBeNull();
  });
});
