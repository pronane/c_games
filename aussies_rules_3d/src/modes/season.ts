/**
 * Season, Premiership Ladder, Knock-out Finals, Career skeleton & Fictional
 * Creation Suite (#697) — pure TypeScript, zero DOM/Three.js, versioned save/load.
 *
 * Uses fictional clubs and players only (no real league/club IP).
 */
import { mulberry32 } from '../rules/engine';
import type { GuernseyPattern } from '../render/guernsey';

export const SEASON_SAVE_VERSION = 1;

export type CompetitionMode = 'league' | 'knockout';

export interface FictionalClub {
  id: string;
  name: string;
  shortName: string;
  primary: string;
  secondary: string;
  pattern: GuernseyPattern;
  rating: number; // 0.55..0.95
  custom?: boolean;
}

export interface LadderRow {
  clubId: string;
  played: number;
  won: number;
  drawn: number;
  lost: number;
  pointsFor: number;
  pointsAgainst: number;
  premiershipPoints: number;
}

export interface SeasonFixture {
  id: string;
  round: number;
  stage: 'regular' | 'semi' | 'final';
  homeId: string;
  awayId: string;
  played: boolean;
  homeGoals: number;
  homeBehinds: number;
  awayGoals: number;
  awayBehinds: number;
}

export interface CareerState {
  managerName: string;
  form: number; // 0..1
  morale: number; // 0..1
  contractYearsLeft: number;
  seasonsCompleted: number;
  premierships: number;
  bestAndFairestVotes: Record<string, number>;
}

export interface SeasonState {
  version: number;
  mode: CompetitionMode;
  leagueName: string;
  seed: number;
  userClubId: string;
  clubs: FictionalClub[];
  round: number;
  roundsTotal: number;
  schedule: SeasonFixture[];
  finals: SeasonFixture[];
  championId: string | null;
  career: CareerState;
}

export const DEFAULT_FICTIONAL_CLUBS: FictionalClub[] = [
  { id: 'seagulls', name: 'Port Phillip Seagulls', shortName: 'PPS', primary: '#0b2545', secondary: '#f2f2f2', pattern: 'hstripes', rating: 0.80 },
  { id: 'stags', name: 'Yarra Valley Stags', shortName: 'YVS', primary: '#1a1a1a', secondary: '#ffd23f', pattern: 'vstripes', rating: 0.78 },
  { id: 'stars', name: 'Southern Cross Stars', shortName: 'SCS', primary: '#12274e', secondary: '#7fd0ff', pattern: 'sash', rating: 0.82 },
  { id: 'rovers', name: 'Kangaroo Valley Rovers', shortName: 'KVR', primary: '#7a1524', secondary: '#f2c53d', pattern: 'hstripes', rating: 0.75 },
  { id: 'ranges', name: 'Redgum Ranges', shortName: 'RGR', primary: '#c8102e', secondary: '#111111', pattern: 'sash', rating: 0.76 },
  { id: 'breakers', name: 'Bayside Breakers', shortName: 'BSB', primary: '#0b3d66', secondary: '#f2f2f2', pattern: 'vstripes', rating: 0.79 },
  { id: 'hawks', name: 'Murray River Hawks', shortName: 'MRH', primary: '#4d2607', secondary: '#f2c53d', pattern: 'vstripes', rating: 0.74 },
  { id: 'titans', name: 'Tablelands Titans', shortName: 'TLT', primary: '#2a1a4d', secondary: '#f2f2f2', pattern: 'solid', rating: 0.77 },
];

function sanitizeHex(hex: string, fallback: string): string {
  return /^#[0-9a-fA-F]{6}$/.test(hex.trim()) ? hex.trim().toLowerCase() : fallback;
}

export function createFictionalClub(spec: {
  id?: string;
  name: string;
  shortName?: string;
  primary: string;
  secondary: string;
  pattern: GuernseyPattern;
  rating?: number;
}): FictionalClub {
  const cleanName = spec.name.trim().slice(0, 32) || 'Custom United';
  const id = (spec.id ?? cleanName.toLowerCase().replace(/[^a-z0-9]+/g, '-')).replace(/^-|-$/g, '') || 'custom-club';
  const shortName = (spec.shortName ?? cleanName.replace(/[^A-Za-z]/g, '').slice(0, 3)).toUpperCase() || 'CUS';
  return {
    id,
    name: cleanName,
    shortName,
    primary: sanitizeHex(spec.primary, '#0b2545'),
    secondary: sanitizeHex(spec.secondary, '#ffd23f'),
    pattern: spec.pattern,
    rating: Math.max(0.55, Math.min(0.95, spec.rating ?? 0.78)),
    custom: true,
  };
}

function buildRoundRobin(clubs: FictionalClub[]): SeasonFixture[] {
  const ids = clubs.map((c) => c.id);
  if (ids.length % 2 === 1) ids.push('__bye__');
  const n = ids.length;
  const rounds = n - 1;
  const fixtures: SeasonFixture[] = [];
  const rot = [...ids];

  for (let r = 0; r < rounds; r++) {
    for (let i = 0; i < n / 2; i++) {
      const a = rot[i];
      const b = rot[n - 1 - i];
      if (a === '__bye__' || b === '__bye__') continue;
      const homeId = r % 2 === 0 ? a : b;
      const awayId = r % 2 === 0 ? b : a;
      fixtures.push({
        id: `r${r + 1}-${homeId}-${awayId}`,
        round: r + 1,
        stage: 'regular',
        homeId,
        awayId,
        played: false,
        homeGoals: 0,
        homeBehinds: 0,
        awayGoals: 0,
        awayBehinds: 0,
      });
    }
    const last = rot.pop()!;
    rot.splice(1, 0, last);
  }
  return fixtures;
}

function buildKnockoutQuarterfinals(clubs: FictionalClub[]): SeasonFixture[] {
  const top8 = clubs.slice(0, 8);
  const fixtures: SeasonFixture[] = [];
  for (let i = 0; i + 1 < top8.length; i += 2) {
    fixtures.push({
      id: `ko-r1-${i / 2 + 1}`,
      round: 1,
      stage: 'regular',
      homeId: top8[i].id,
      awayId: top8[i + 1].id,
      played: false,
      homeGoals: 0,
      homeBehinds: 0,
      awayGoals: 0,
      awayBehinds: 0,
    });
  }
  return fixtures;
}

export function createSeason(opts: {
  mode?: CompetitionMode;
  leagueName?: string;
  seed?: number;
  userClubId?: string;
  clubs?: FictionalClub[];
  managerName?: string;
} = {}): SeasonState {
  const clubs = (opts.clubs && opts.clubs.length >= 4 ? opts.clubs : DEFAULT_FICTIONAL_CLUBS).map((c) => ({ ...c }));
  const mode: CompetitionMode = opts.mode ?? 'league';
  const userClubId = clubs.some((c) => c.id === opts.userClubId) ? opts.userClubId! : clubs[0].id;
  const schedule = mode === 'league' ? buildRoundRobin(clubs) : buildKnockoutQuarterfinals(clubs);
  const roundsTotal = mode === 'league' ? Math.max(...schedule.map((f) => f.round)) : 1;

  return {
    version: SEASON_SAVE_VERSION,
    mode,
    leagueName: (opts.leagueName ?? 'Southern Premiership').trim() || 'Southern Premiership',
    seed: opts.seed ?? 2026,
    userClubId,
    clubs,
    round: 1,
    roundsTotal,
    schedule,
    finals: [],
    championId: null,
    career: {
      managerName: (opts.managerName ?? 'Coach Reid').trim() || 'Coach Reid',
      form: 0.65,
      morale: 0.72,
      contractYearsLeft: 2,
      seasonsCompleted: 0,
      premierships: 0,
      bestAndFairestVotes: Object.fromEntries(clubs.map((c) => [c.id, 0])),
    },
  };
}

export function scoreOf(goals: number, behinds: number): number {
  return goals * 6 + behinds;
}

export function ladderPercentage(row: LadderRow): number {
  if (row.pointsAgainst <= 0) return row.pointsFor > 0 ? 999.9 : 100.0;
  return Number(((row.pointsFor / row.pointsAgainst) * 100).toFixed(1));
}

export function computeLadder(season: SeasonState): LadderRow[] {
  const map = new Map<string, LadderRow>();
  for (const c of season.clubs) {
    map.set(c.id, {
      clubId: c.id,
      played: 0,
      won: 0,
      drawn: 0,
      lost: 0,
      pointsFor: 0,
      pointsAgainst: 0,
      premiershipPoints: 0,
    });
  }
  for (const f of season.schedule) {
    if (!f.played) continue;
    const h = map.get(f.homeId);
    const a = map.get(f.awayId);
    if (!h || !a) continue;
    const hs = scoreOf(f.homeGoals, f.homeBehinds);
    const as = scoreOf(f.awayGoals, f.awayBehinds);
    h.played++; a.played++;
    h.pointsFor += hs; h.pointsAgainst += as;
    a.pointsFor += as; a.pointsAgainst += hs;
    if (hs > as) {
      h.won++; h.premiershipPoints += 4; a.lost++;
    } else if (as > hs) {
      a.won++; a.premiershipPoints += 4; h.lost++;
    } else {
      h.drawn++; a.drawn++;
      h.premiershipPoints += 2; a.premiershipPoints += 2;
    }
  }
  return [...map.values()].sort((a, b) => {
    if (b.premiershipPoints !== a.premiershipPoints) return b.premiershipPoints - a.premiershipPoints;
    const pctDiff = ladderPercentage(b) - ladderPercentage(a);
    if (Math.abs(pctDiff) > 0.01) return pctDiff;
    return b.pointsFor - a.pointsFor;
  });
}

function simulateAiFixture(f: SeasonFixture, clubs: FictionalClub[], rng: () => number): void {
  const home = clubs.find((c) => c.id === f.homeId);
  const away = clubs.find((c) => c.id === f.awayId);
  const hr = home?.rating ?? 0.75;
  const ar = away?.rating ?? 0.75;
  const hg = Math.max(4, Math.round(8 + (hr - 0.7) * 20 + rng() * 8));
  const hb = Math.max(3, Math.round(6 + rng() * 8));
  const ag = Math.max(4, Math.round(8 + (ar - 0.7) * 20 + rng() * 8));
  const ab = Math.max(3, Math.round(6 + rng() * 8));
  f.homeGoals = hg;
  f.homeBehinds = hb;
  f.awayGoals = ag;
  f.awayBehinds = ab;
  if (f.stage !== 'regular' && scoreOf(hg, hb) === scoreOf(ag, ab)) {
    f.homeBehinds += 1; // finals golden point
  }
  f.played = true;
}

function advanceFinalsIfReady(season: SeasonState, rng: () => number): void {
  if (season.championId) return;
  const regularDone = season.schedule.every((f) => f.played);
  if (!regularDone) return;

  if (season.finals.length === 0) {
    if (season.mode === 'league') {
      const ladder = computeLadder(season);
      if (ladder.length < 4) return;
      season.finals.push(
        {
          id: 'semi-1',
          round: season.roundsTotal + 1,
          stage: 'semi',
          homeId: ladder[0].clubId,
          awayId: ladder[3].clubId,
          played: false,
          homeGoals: 0, homeBehinds: 0, awayGoals: 0, awayBehinds: 0,
        },
        {
          id: 'semi-2',
          round: season.roundsTotal + 1,
          stage: 'semi',
          homeId: ladder[1].clubId,
          awayId: ladder[2].clubId,
          played: false,
          homeGoals: 0, homeBehinds: 0, awayGoals: 0, awayBehinds: 0,
        },
      );
      season.round = season.roundsTotal + 1;
      return;
    }
    const winners = season.schedule.map((f) =>
      scoreOf(f.homeGoals, f.homeBehinds) >= scoreOf(f.awayGoals, f.awayBehinds) ? f.homeId : f.awayId
    );
    if (winners.length >= 4) {
      season.finals.push(
        {
          id: 'ko-semi-1', round: 2, stage: 'semi',
          homeId: winners[0], awayId: winners[1],
          played: false, homeGoals: 0, homeBehinds: 0, awayGoals: 0, awayBehinds: 0,
        },
        {
          id: 'ko-semi-2', round: 2, stage: 'semi',
          homeId: winners[2], awayId: winners[3],
          played: false, homeGoals: 0, homeBehinds: 0, awayGoals: 0, awayBehinds: 0,
        },
      );
      season.round = 2;
      return;
    }
  }

  const semis = season.finals.filter((f) => f.stage === 'semi');
  const final = season.finals.find((f) => f.stage === 'final');
  if (semis.length === 2 && semis.every((s) => s.played) && !final) {
    const w1 = scoreOf(semis[0].homeGoals, semis[0].homeBehinds) >= scoreOf(semis[0].awayGoals, semis[0].awayBehinds)
      ? semis[0].homeId : semis[0].awayId;
    const w2 = scoreOf(semis[1].homeGoals, semis[1].homeBehinds) >= scoreOf(semis[1].awayGoals, semis[1].awayBehinds)
      ? semis[1].homeId : semis[1].awayId;
    season.finals.push({
      id: 'grand-final',
      round: season.round + 1,
      stage: 'final',
      homeId: w1,
      awayId: w2,
      played: false,
      homeGoals: 0, homeBehinds: 0, awayGoals: 0, awayBehinds: 0,
    });
    season.round += 1;
    // If user didn't qualify for Grand Final, simulate it automatically.
    const gf = season.finals[season.finals.length - 1];
    if (gf.homeId !== season.userClubId && gf.awayId !== season.userClubId) {
      simulateAiFixture(gf, season.clubs, rng);
      finalizeChampion(season, gf);
    }
    return;
  }

  if (final && final.played && !season.championId) {
    finalizeChampion(season, final);
  }
}

function finalizeChampion(season: SeasonState, final: SeasonFixture): void {
  const hs = scoreOf(final.homeGoals, final.homeBehinds);
  const as = scoreOf(final.awayGoals, final.awayBehinds);
  season.championId = hs >= as ? final.homeId : final.awayId;
  season.career.seasonsCompleted += 1;
  if (season.championId === season.userClubId) season.career.premierships += 1;
}

export function nextUserFixture(season: SeasonState): SeasonFixture | null {
  if (season.championId) return null;
  const reg = season.schedule.find(
    (f) => !f.played && (f.homeId === season.userClubId || f.awayId === season.userClubId)
  );
  if (reg) return reg;
  const fin = season.finals.find(
    (f) => !f.played && (f.homeId === season.userClubId || f.awayId === season.userClubId)
  );
  return fin ?? null;
}

export function recordSeasonMatch(
  season: SeasonState,
  fixtureId: string,
  homeGoals: number,
  homeBehinds: number,
  awayGoals: number,
  awayBehinds: number,
): void {
  const all = [...season.schedule, ...season.finals];
  const f = all.find((x) => x.id === fixtureId);
  if (!f || f.played) return;
  f.homeGoals = Math.max(0, Math.floor(homeGoals));
  f.homeBehinds = Math.max(0, Math.floor(homeBehinds));
  f.awayGoals = Math.max(0, Math.floor(awayGoals));
  f.awayBehinds = Math.max(0, Math.floor(awayBehinds));
  f.played = true;

  const hs = scoreOf(f.homeGoals, f.homeBehinds);
  const as = scoreOf(f.awayGoals, f.awayBehinds);
  const winner = hs > as ? f.homeId : as > hs ? f.awayId : null;
  if (winner) {
    season.career.bestAndFairestVotes[winner] = (season.career.bestAndFairestVotes[winner] ?? 0) + 3;
  }
  if (f.homeId === season.userClubId || f.awayId === season.userClubId) {
    const userWon = winner === season.userClubId;
    season.career.form = Math.max(0.2, Math.min(1, season.career.form + (userWon ? 0.08 : -0.06)));
    season.career.morale = Math.max(0.2, Math.min(1, season.career.morale + (userWon ? 0.07 : -0.05)));
  }

  const rng = mulberry32(season.seed ^ (f.round * 7919 + all.indexOf(f) * 101));
  for (const peer of all) {
    if (!peer.played && peer.round === f.round && peer.homeId !== season.userClubId && peer.awayId !== season.userClubId) {
      simulateAiFixture(peer, season.clubs, rng);
    }
  }
  if (f.stage === 'regular') {
    const remainingInRound = season.schedule.some((x) => x.round === season.round && !x.played);
    if (!remainingInRound && season.round < season.roundsTotal) season.round++;
  }
  advanceFinalsIfReady(season, rng);
  // If user didn't reach semis, simulate any unplayed semis then GF cleanly.
  const semis = season.finals.filter((x) => x.stage === 'semi' && !x.played && x.homeId !== season.userClubId && x.awayId !== season.userClubId);
  if (semis.length > 0 && !nextUserFixture(season)) {
    for (const s of semis) simulateAiFixture(s, season.clubs, rng);
    advanceFinalsIfReady(season, rng);
  }
}

export function addCustomClubToSeason(
  season: SeasonState,
  club: FictionalClub,
  replaceSlotIndex = 0,
): SeasonState {
  const clubs = season.clubs.map((c) => ({ ...c }));
  const idx = Math.max(0, Math.min(clubs.length - 1, replaceSlotIndex));
  clubs[idx] = { ...club, custom: true };
  return createSeason({
    mode: season.mode,
    leagueName: season.leagueName,
    seed: season.seed,
    userClubId: clubs[idx].id,
    clubs,
    managerName: season.career.managerName,
  });
}

export function serializeSeason(season: SeasonState): string {
  return JSON.stringify(season);
}

export function deserializeSeason(raw: string): SeasonState | null {
  try {
    const parsed = JSON.parse(raw) as Partial<SeasonState>;
    if (!parsed || parsed.version !== SEASON_SAVE_VERSION) return null;
    if (!Array.isArray(parsed.clubs) || parsed.clubs.length < 4) return null;
    if (!Array.isArray(parsed.schedule) || !Array.isArray(parsed.finals)) return null;
    if (typeof parsed.userClubId !== 'string' || !parsed.clubs.some((c) => c.id === parsed.userClubId)) return null;
    if (!parsed.career || typeof parsed.career.managerName !== 'string') return null;
    return parsed as SeasonState;
  } catch {
    return null;
  }
}
