/** Owned Meshy presentation clips. Does not grant gameplay actions or schedule contact. */
export const OWNED_MOVES = ['bounce', 'celebrate', 'drop_punt', 'fall', 'get_up',
  'handball', 'mark', 'pick_up', 'ruck_tap', 'set_shot', 'shepherd', 'sidestep',
  'smother', 'snap', 'speccy', 'sprint', 'tackle'] as const;

const REPLACEMENTS: Record<string, string> = {
  drop_kick: 'set_shot', kick_run: 'drop_punt', hand_pass: 'handball',
  tackle_reach: 'tackle', catch: 'mark', celebrate_jump: 'celebrate',
  knocked_down: 'fall', get_up: 'get_up', pickup: 'pick_up', sidestep: 'sidestep',
};

/** Resolve only when installed, retaining the original squad as a fallback. */
export function ownedClip(id: string, available: { has(id: string): boolean }): string {
  const move = REPLACEMENTS[id] ?? (OWNED_MOVES.includes(id as typeof OWNED_MOVES[number]) ? id : '');
  const candidate = `mz_aussie_${move}`;
  return move && available.has(candidate) ? candidate : id;
}
