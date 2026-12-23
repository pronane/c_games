/** Owned Meshy presentation clips. Does not grant gameplay actions or schedule contact. */
export const OWNED_MOVES = ['bounce', 'celebrate', 'drop_punt', 'fall', 'get_up',
  'handball', 'mark', 'pick_up', 'ruck_tap', 'set_shot', 'shepherd', 'sidestep',
  'smother', 'snap', 'speccy', 'sprint', 'tackle'] as const;

const REPLACEMENTS: Record<string, string> = {
  drop_kick: 'set_shot', kick_run: 'drop_punt', hand_pass: 'handball',
  tackle_reach: 'tackle', catch: 'mark', celebrate_jump: 'celebrate',
  knocked_down: 'fall', tackled_forward: 'fall', tackled_back: 'fall', get_up: 'get_up', pickup: 'pick_up', sidestep: 'sidestep',
};

/** Moves from public/assets/afl_moves.glb (tools/build_moves.py), preferred over both older sets. */
const LIBRARY: Record<string, string> = {
  kick_run: 'afl_running_kick', catch: 'afl_overhead_mark', speccy: 'afl_leaping_mark', tackle_reach: 'afl_wrap_tackle',
  tackled_forward: 'afl_tackled_forward', tackled_back: 'afl_tackled_back',
};
/** Every clip that is a mark, so a wind-up already under way is kept when the ball arrives. */
export const MARK_CLIPS: ReadonlySet<string> = new Set([
  'catch', 'mz_aussie_mark', 'mz_aussie_speccy', 'afl_overhead_mark', 'afl_leaping_mark',
]);
/** Taken on the chest without breaking stride: the arms come from this clip, the legs keep running. */
export const CHEST_MARK_CLIP = 'mz_aussie_mark';

/** The ruckman's leap at a ball-up; his hand is at full stretch LEAP_S (sim/ruckContest.ts) into it. */
export const RUCK_CLIP = 'afl_ruck_tap';

/** Resolve only when installed, retaining the original squad as a fallback. */
export function ownedClip(id: string, available: { has(id: string): boolean }): string {
  const library = LIBRARY[id];
  if (library && available.has(library)) return library;
  if (id === 'chest_mark') return available.has(CHEST_MARK_CLIP) ? CHEST_MARK_CLIP : 'catch';
  const move = REPLACEMENTS[id] ?? (OWNED_MOVES.includes(id as typeof OWNED_MOVES[number]) ? id : '');
  const candidate = `mz_aussie_${move}`;
  return move && available.has(candidate) ? candidate : id;
}
