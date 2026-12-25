/**
 * The player's own keys. KEYBOARD_MAP is where everyone starts; a binding replaces the keys of one action.
 */
import { KEYBOARD_MAP, type GameAction } from './mappings';

/** Actions a player can put on another key, in the order the controls screen lists them. */
export const REBINDABLE: readonly { action: GameAction; label: string }[] = [
  { action: 'moveUp', label: 'Move up' },
  { action: 'moveDown', label: 'Move down' },
  { action: 'moveLeft', label: 'Move left' },
  { action: 'moveRight', label: 'Move right' },
  { action: 'kick', label: 'Kick (hold) / set shot' },
  { action: 'handball', label: 'Handball' },
  { action: 'tackle', label: 'Tackle / fend off / ruck leap' },
  { action: 'sprint', label: 'Sprint' },
  { action: 'switchPlayer', label: 'Switch player' },
  { action: 'bounce', label: 'Bounce' },
  { action: 'aimLeft', label: 'Aim a set shot left' },
  { action: 'aimRight', label: 'Aim a set shot right' },
  { action: 'camera', label: 'Change camera' },
  { action: 'toggleMarkers', label: 'Player markers' },
  { action: 'replay', label: 'Replay' },
];

export type KeyMap = Record<string, GameAction>;

/** Keys that always do the same job, so nobody can lock himself out of the menus. */
const FIXED = new Set(['Escape', 'Enter', 'Backspace']);

export function keysFor(map: KeyMap, action: GameAction): string[] {
  return Object.keys(map).filter((k) => map[k] === action);
}

/**
 * Put `action` on `code`. If another action would be left with no key at all, it takes over the first
 * key this one gave up, so every action can always be reached. Returns null for a key that is not free.
 */
export function rebind(map: KeyMap, action: GameAction, code: string): KeyMap | null {
  if (!code || FIXED.has(code)) return null;
  const given = keysFor(map, action);
  const taken = map[code];
  const out: KeyMap = {};
  for (const [k, a] of Object.entries(map)) if (a !== action && k !== code) out[k] = a;
  out[code] = action;
  if (taken && taken !== action && keysFor(out, taken).length === 0) {
    const swap = given.find((k) => k !== code);
    if (!swap) return null;
    out[swap] = taken;
  }
  return out;
}

/** Saved keys, checked: anything odd in storage falls back to the standard set. */
export function parseKeyMap(raw: string | null): KeyMap {
  const standard = { ...KEYBOARD_MAP };
  if (!raw) return standard;
  try {
    const saved = JSON.parse(raw) as Record<string, unknown>;
    const known = new Set<string>(Object.values(KEYBOARD_MAP));
    const map: KeyMap = {};
    for (const [code, action] of Object.entries(saved)) {
      if (typeof action !== 'string' || !known.has(action)) return standard;
      map[code] = action as GameAction;
    }
    for (const k of FIXED) map[k] = KEYBOARD_MAP[k];
    for (const action of known) if (!keysFor(map, action as GameAction).length) return standard;
    return map;
  } catch {
    return standard;
  }
}

/** What is printed on the key. */
export function keyLabel(code: string): string {
  if (code.startsWith('Key')) return code.slice(3);
  if (code.startsWith('Digit')) return code.slice(5);
  const names: Record<string, string> = {
    ArrowUp: '↑', ArrowDown: '↓', ArrowLeft: '←', ArrowRight: '→', Space: 'Space', ShiftLeft: 'Shift',
    ShiftRight: 'Right Shift', ControlLeft: 'Ctrl', ControlRight: 'Right Ctrl', AltLeft: 'Alt', AltRight: 'Right Alt',
  };
  return names[code] ?? code.replace(/^Numpad/, 'Num ');
}

/** Prompt for an action on the device last used. */
const PAD_LABELS: Partial<Record<GameAction, string>> = {
  kick: 'A / ✕', handball: 'B / ○', tackle: 'X / □', switchPlayer: 'Y / △', bounce: 'LB', sprint: 'RT',
  camera: 'L3', pause: 'Start', aimLeft: 'Right stick', aimRight: 'Right stick',
};
const TOUCH_LABELS: Partial<Record<GameAction, string>> = {
  kick: 'KICK', handball: 'HAND', tackle: 'TACKLE', switchPlayer: 'SWITCH', sprint: 'SPRINT',
};
export type Device = 'keyboard' | 'gamepad' | 'touch';

export function promptFor(action: GameAction, device: Device, map: KeyMap): string {
  if (device === 'gamepad' && PAD_LABELS[action]) return PAD_LABELS[action]!;
  if (device === 'touch' && TOUCH_LABELS[action]) return TOUCH_LABELS[action]!;
  const key = keysFor(map, action)[0];
  return key ? keyLabel(key) : '—';
}
