import type { TeamColors } from './ui';

const STORAGE_KEY = 'aussie-rules.custom-club-profiles.v1';
const PATTERNS = new Set(['solid', 'vstripes', 'hstripes', 'sash']);
const NAME_RE = /^[A-Za-z0-9][A-Za-z0-9 '_-]{0,30}$/;
const COLOR_RE = /^#[0-9a-f]{6}$/i;
const MAX_CUSTOM_PROFILES = 24;

export interface ClubProfileStorage {
  getItem(key: string): string | null;
  setItem(key: string, value: string): void;
}

function isProfile(value: unknown): value is TeamColors {
  if (!value || typeof value !== 'object') return false;
  const p = value as Partial<TeamColors>;
  return typeof p.name === 'string' && p.name === p.name.trim() && !p.name.includes('  ') && NAME_RE.test(p.name) &&
    typeof p.primary === 'string' && COLOR_RE.test(p.primary) &&
    typeof p.secondary === 'string' && COLOR_RE.test(p.secondary) &&
    typeof p.pattern === 'string' && PATTERNS.has(p.pattern);
}

export function loadClubProfiles(storage: ClubProfileStorage, reservedNames: string[] = []): TeamColors[] {
  let raw: string | null;
  try { raw = storage.getItem(STORAGE_KEY); } catch { return []; }
  if (!raw) return [];
  try {
    const parsed: unknown = JSON.parse(raw);
    if (!Array.isArray(parsed)) return [];
    const used = new Set(reservedNames.map((name) => name.toLocaleLowerCase()));
    const result: TeamColors[] = [];
    for (const item of parsed) {
      if (!isProfile(item)) continue;
      const key = item.name.toLocaleLowerCase();
      if (used.has(key)) continue;
      used.add(key);
      result.push({ ...item });
      if (result.length === MAX_CUSTOM_PROFILES) break;
    }
    return result;
  } catch { return []; }
}

export function saveClubProfile(
  storage: ClubProfileStorage,
  profile: TeamColors,
  reservedNames: string[] = [],
): boolean {
  if (!isProfile(profile)) return false;
  const existing = loadClubProfiles(storage, reservedNames);
  const used = new Set([...reservedNames, ...existing.map((p) => p.name)].map((name) => name.toLocaleLowerCase()));
  if (used.has(profile.name.toLocaleLowerCase()) || existing.length >= MAX_CUSTOM_PROFILES) return false;
  try {
    storage.setItem(STORAGE_KEY, JSON.stringify([...existing, profile]));
    return true;
  } catch { return false; }
}
