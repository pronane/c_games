import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { REBINDABLE, keyLabel, keysFor, parseKeyMap, promptFor, rebind } from '../src/input/bindings';
import { InputManager } from '../src/input/input';
import { GAMEPAD_BUTTONS, KEYBOARD_MAP, TOUCH_BUTTONS } from '../src/input/mappings';
import { SAVED_CONTROLS, applySettings, readSettings, type SettingControl } from '../src/ui/savedSettings';
import { AFL_SETTINGS } from '../src/rules/types';
import { MatchSim, emptyHumanIntent } from '../src/sim/match';

type Pad = { id: string; index: number; connected: boolean; mapping: string; axes: number[]; buttons: { pressed: boolean }[] } | null;
let pads: Pad[] = [];
const pad = (down: number[] = [], axes = [0, 0, 0, 0]): Pad => ({
  id: 'pad', index: 0, connected: true, mapping: 'standard', axes,
  buttons: Array.from({ length: 17 }, (_, i) => ({ pressed: down.includes(i) })),
});

beforeEach(() => {
  pads = [];
  vi.stubGlobal('window', { addEventListener: () => undefined });
  vi.stubGlobal('navigator', { maxTouchPoints: 0, getGamepads: () => pads });
});
afterEach(() => vi.unstubAllGlobals());

describe('a press is one action, and is never lost (#492)', () => {
  it('counts a tap that began and ended between two frames', () => {
    const input = new InputManager();
    input.keyDown('KeyE');
    input.keyUp('KeyE');
    expect(input.poll().handball).toBe(true);
    expect(input.poll().handball).toBe(false);
    input.keyDown('Space');
    input.keyUp('Space');
    expect(input.poll()).toMatchObject({ kickHeld: true, kickReleased: false });
    expect(input.poll()).toMatchObject({ kickHeld: false, kickReleased: true });
    expect(input.poll().kickReleased).toBe(false);
  });

  it('does a held key, button or touch once', () => {
    const input = new InputManager();
    input.isTouchDevice = true;
    const count = (press: () => void, of: 'handball' | 'switchPlayer') => {
      press();
      let n = 0;
      for (let i = 0; i < 20; i++) if (input.poll()[of]) n++;
      input.letGo();
      pads = [];
      input.poll();
      return n;
    };
    const { x, y } = TOUCH_BUTTONS.switchPlayer;
    expect(count(() => input.keyDown('KeyQ'), 'switchPlayer')).toBe(1);
    expect(count(() => { pads = [pad([3])]; }, 'switchPlayer')).toBe(1);
    expect(count(() => input.touchDown(1, x, y), 'switchPlayer')).toBe(1); // it used to switch on every frame
    expect(count(() => input.touchDown(2, TOUCH_BUTTONS.handball.x, TOUCH_BUTTONS.handball.y), 'handball')).toBe(1);
  });

  it('lets go of a touch button when the finger lifts somewhere else', () => {
    const input = new InputManager();
    input.isTouchDevice = true;
    input.touchDown(5, TOUCH_BUTTONS.kick.x, TOUCH_BUTTONS.kick.y);
    input.touchDown(6, 0.2, 0.6);
    expect(input.poll().kickHeld).toBe(true);
    input.touchMove(5, 0.6, 0.1);
    input.touchUp(5);
    expect(input.poll()).toMatchObject({ kickHeld: false, kickReleased: true });
    expect(input.poll().moveZ).toBeLessThan(0); // the other thumb is still steering
  });

  it('drops a kick being held when the window loses the keyboard, instead of taking it', () => {
    const input = new InputManager();
    input.keyDown('Space');
    input.poll();
    input.letGo();
    expect(input.poll()).toMatchObject({ kickHeld: false, kickReleased: false });
  });

  it('a pad lying idle does not switch off the aiming keys', () => {
    pads = [null, pad()];
    const input = new InputManager();
    input.keyDown('KeyX');
    expect(input.poll().aimZ).toBe(1);
    pads = [null, pad([], [0, 0, -1, 0])];
    expect(input.poll().aimZ).toBe(-1);
  });

  it('a stick inside the dead zone does nothing and at full push is full speed', () => {
    const input = new InputManager();
    pads = [pad([], [0.15, 0.1, 0, 0])];
    expect(input.poll()).toMatchObject({ moveX: 0, moveZ: 0 });
    pads = [pad([], [1, 0, 0, 0])];
    expect(input.poll().moveX).toBeCloseTo(1, 5);
  });
});

describe('changing keys (#504)', () => {
  it('puts an action on a new key and leaves every action reachable', () => {
    let map = parseKeyMap(null);
    for (const [action, code] of [['handball', 'KeyF'], ['kick', 'KeyG'], ['moveUp', 'KeyI'], ['tackle', 'Space'], ['aimLeft', 'KeyB']] as const) {
      const next = rebind(map, action, code)!;
      expect(keysFor(next, action)).toEqual([code]);
      for (const { action: a } of REBINDABLE) expect(keysFor(next, a).length, a).toBeGreaterThan(0);
      map = next;
    }
    expect(parseKeyMap(JSON.stringify(map))).toEqual(map);
  });

  it('keeps Esc, Enter and Backspace for the menus', () => {
    for (const code of ['Escape', 'Enter', 'Backspace']) expect(rebind(parseKeyMap(null), 'kick', code)).toBeNull();
  });

  it('falls back to the standard keys when what was saved makes no sense', () => {
    for (const raw of ['', '{', '[]', '{"KeyA":"fly"}', '{"KeyA":"kick"}', 'null']) expect(parseKeyMap(raw)).toEqual(KEYBOARD_MAP);
  });

  it('plays with the new key', () => {
    const input = new InputManager();
    input.keyMap = rebind(input.keyMap, 'handball', 'KeyH')!;
    input.keyDown('KeyE');
    expect(input.poll().handball).toBe(false);
    input.keyDown('KeyH');
    expect(input.poll().handball).toBe(true);
  });

  it('names the control on the device in use', () => {
    const map = rebind(parseKeyMap(null), 'handball', 'KeyH')!;
    expect(promptFor('handball', 'keyboard', map)).toBe('H');
    expect(promptFor('handball', 'gamepad', map)).toContain('B');
    expect(promptFor('handball', 'touch', map)).toBe('HAND');
    expect(promptFor('bounce', 'touch', map)).toBe('B'); // no touch button for it
    expect([keyLabel('Space'), keyLabel('Digit4'), keyLabel('ArrowUp')]).toEqual(['Space', '4', '↑']);
    const input = new InputManager();
    pads = [pad([0])];
    input.poll();
    expect(input.device).toBe('gamepad');
    input.keyDown('KeyW');
    expect(input.device).toBe('keyboard');
  });

  it('the camera is on both sticks of a pad, as the controls screen says', () => {
    expect([GAMEPAD_BUTTONS[10], GAMEPAD_BUTTONS[11]]).toEqual(['camera', 'camera']);
  });
});

describe('settings are kept between visits (#504)', () => {
  const page = (): Record<string, SettingControl> => Object.fromEntries(SAVED_CONTROLS.map((id) => [id, id === 'chk-sound'
    ? { type: 'checkbox', value: 'on', checked: true }
    : { type: 'select-one', value: 'a', options: [{ value: 'a' }, { value: 'b' }] }]));

  it('come back as they were left', () => {
    const before = page();
    before['sel-difficulty'].value = 'b';
    before['chk-sound'].checked = false;
    const after = page();
    applySettings(JSON.stringify(readSettings((id) => before[id])), (id) => after[id]);
    expect(after).toEqual(before);
  });

  it('ignore anything the menu does not offer', () => {
    const after = page();
    expect(applySettings('{"sel-speed":"warp","chk-sound":"yes","sel-tod":"b"}', (id) => after[id])).toEqual(['sel-tod']);
    expect(after['sel-speed'].value).toBe('a');
    for (const raw of [null, '', '{', 'null', '7']) expect(applySettings(raw, (id) => after[id])).toEqual([]);
  });
});

describe('switching (#492)', () => {
  it('goes to the nearest team-mate, then the next one, and holds the choice', () => {
    const sim = new MatchSim({ ...AFL_SETTINGS, seed: 9 }, 'afl', 0);
    sim.start();
    for (let i = 0; i < 900 && (sim.state.phase !== 'live' || sim.ruck.on); i++) sim.update(1 / 60, emptyHumanIntent());
    const them = sim.state.players.find((p) => p.team === 1 && !p.onBench && !p.down)!;
    Object.assign(them, { x: 5, z: 5 });
    sim.engine.giveBallTo(them.id);
    sim.update(1 / 60, emptyHumanIntent());
    const far = (id: number) => { const p = sim.state.players.find((q) => q.id === id)!; return Math.hypot(p.x - sim.state.ball.x, p.z - sim.state.ball.z); };
    const others = sim.state.players.filter((p) => p.team === 0 && !p.onBench && !p.down && p.id !== sim.controlledId).map((p) => p.id).sort((a, b) => far(a) - far(b));
    sim.switchPlayer();
    expect(sim.controlledId).toBe(others[0]);
    sim.switchPlayer();
    expect(sim.controlledId).toBe(others[1]);
    sim.switchPlayer();
    expect(sim.controlledId).toBe(others[2]);
  });
});
