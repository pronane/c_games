/**
 * InputManager — keyboard + mouse, gamepads (controllers) and touch, merged
 * into one InputFrame per human player slot, with rumble on controllers.
 * A second slot can be polled; the match uses only the first.
 */
import {
  EdgeDetector,
  GAMEPAD_AXES,
  GAMEPAD_BUTTONS,
  GameAction,
  KEYBOARD_MAP,
  TOUCH_BUTTONS,
  TOUCH_STICK,
  applyDeadZone,
  emptyInputFrame,
  InputFrame,
  touchButtonAt,
  touchStickDelta,
} from './mappings';
import { promptFor, type Device, type KeyMap } from './bindings';

export interface GamepadSnapshot {
  index: number;
  id: string;
  connected: boolean;
}

/** Actions that happen once per press, however long the button is held. */
const TOUCH_EDGES: ReadonlySet<string> = new Set(['handball', 'switchPlayer']);

export class InputManager {
  private keys = new Set<string>();
  /** Pressed since the last poll, so a tap shorter than a frame still counts. */
  private tapped = new Set<string>();
  private keyEdges = new EdgeDetector();
  private touchEdges = new EdgeDetector();
  private kickWasHeld = new Set<string>();
  private touchStick: { x: number; y: number } = { x: 0, y: 0 };
  /** What each finger went down on. It keeps that until it is lifted, wherever it slides. */
  private fingers = new Map<number, string>();
  private touchTapped = new Set<string>();
  private padButtonsPrev: boolean[][] = [[], []];
  private padKickHeld: boolean[] = [false, false];
  private warnedNonStandard = new Set<string>();
  isTouchDevice = false;
  /** The device last used, for the prompts on screen. */
  device: Device = 'keyboard';
  keyMap: KeyMap = { ...KEYBOARD_MAP };
  /** Slot 0 = keyboard/gamepad0/touch; slot 1 = gamepad 1. */
  slots = 2;

  constructor(target: HTMLElement | null = null) {
    if (typeof window === 'undefined') return; // headless (tests)
    this.isTouchDevice =
      'ontouchstart' in window || (navigator.maxTouchPoints ?? 0) > 0;
    if (this.isTouchDevice) this.device = 'touch';

    window.addEventListener('keydown', (e) => {
      // Typing a club name is not playing.
      if (/^(INPUT|TEXTAREA)$/.test((e.target as HTMLElement | null)?.tagName ?? '')) return;
      if (e.code === 'Tab' || e.code === 'Space' || e.code.startsWith('Arrow')) {
        e.preventDefault();
      }
      this.keyDown(e.code);
    });
    window.addEventListener('keyup', (e) => this.keyUp(e.code));
    window.addEventListener('blur', () => this.letGo());

    if (target) {
      this.bindTouch(target);
    }
    window.addEventListener('gamepadconnected', (e) => {
      // eslint-disable-next-line no-console
      console.log('[input] gamepad connected:', (e as GamepadEvent).gamepad.id);
    });
  }

  keyDown(code: string): void {
    if (!this.keys.has(code)) this.tapped.add(code);
    this.keys.add(code);
    this.device = 'keyboard';
  }

  keyUp(code: string): void {
    this.keys.delete(code);
  }

  /** Everything is let go when the window loses the keyboard, and a kick being held is dropped, not taken. */
  letGo(): void {
    this.keys.clear();
    this.tapped.clear();
    this.fingers.clear();
    this.touchTapped.clear();
    this.touchStick = { x: 0, y: 0 };
    this.kickWasHeld.clear();
    this.padKickHeld = [false, false];
  }

  touchDown(id: number, px: number, py: number): void {
    const on = px < 0.5 ? 'stick' : touchButtonAt(px, py);
    if (!on) return;
    this.device = 'touch';
    this.fingers.set(id, on);
    if (on === 'stick') this.touchMove(id, px, py);
    else this.touchTapped.add(on);
  }

  touchMove(id: number, px: number, py: number): void {
    if (this.fingers.get(id) !== 'stick') return;
    this.touchStick = touchStickDelta(px, py, TOUCH_STICK.originX, TOUCH_STICK.originY, TOUCH_STICK.radius);
  }

  touchUp(id: number): void {
    if (this.fingers.get(id) === 'stick') this.touchStick = { x: 0, y: 0 };
    this.fingers.delete(id);
  }

  private bindTouch(target: HTMLElement): void {
    const each = (e: TouchEvent, act: (id: number, px: number, py: number) => void) => {
      e.preventDefault();
      const r = target.getBoundingClientRect();
      for (const t of Array.from(e.changedTouches)) act(t.identifier, (t.clientX - r.left) / r.width, (t.clientY - r.top) / r.height);
    };
    const options = { passive: false };
    target.addEventListener('touchstart', (e) => each(e, (id, x, y) => this.touchDown(id, x, y)), options);
    target.addEventListener('touchmove', (e) => each(e, (id, x, y) => this.touchMove(id, x, y)), options);
    target.addEventListener('touchend', (e) => each(e, (id) => this.touchUp(id)), options);
    target.addEventListener('touchcancel', (e) => each(e, (id) => this.touchUp(id)), options);
  }

  /** What an action is called on the device in use. */
  prompt(action: GameAction): string {
    return promptFor(action, this.device, this.keyMap);
  }

  /** Poll everything and produce a frame for one human slot. */
  poll(slot = 0): InputFrame {
    const frame = emptyInputFrame();

    if (typeof window === 'undefined') return frame;

    // ------------------------------------------------------------- keyboard
    if (slot === 0) {
      const pressed = new Set<string>();
      for (const code of new Set([...this.keys, ...this.tapped])) {
        const action = this.keyMap[code];
        if (action) pressed.add(action);
      }
      this.tapped.clear();
      const edges = this.keyEdges.update(pressed);

      if (pressed.has('moveUp')) frame.moveZ -= 1;
      if (pressed.has('moveDown')) frame.moveZ += 1;
      if (pressed.has('moveLeft')) frame.moveX -= 1;
      if (pressed.has('moveRight')) frame.moveX += 1;
      frame.sprint = pressed.has('sprint');

      const kickNow = pressed.has('kick');
      frame.kickHeld = kickNow;
      frame.kickReleased = this.kickWasHeld.has('kb') && !kickNow;
      if (kickNow) this.kickWasHeld.add('kb');
      else this.kickWasHeld.delete('kb');

      frame.handball = edges.has('handball');
      frame.tackle = pressed.has('tackle');
      frame.switchPlayer = edges.has('switchPlayer');
      frame.bounce = edges.has('bounce');
      frame.pause = edges.has('pause');
      frame.confirm = edges.has('confirm');
      frame.back = edges.has('back');
      frame.camera = edges.has('camera');
      frame.toggleMarkers = edges.has('toggleMarkers');
      frame.replay = edges.has('replay');
      // Z/X bend a set shot (keyboard equivalent of the right stick)
      frame.aimZ = (pressed.has('aimRight') ? 1 : 0) - (pressed.has('aimLeft') ? 1 : 0);
    }

    // --------------------------------------------------------------- touch
    if (slot === 0 && this.isTouchDevice) {
      frame.moveX += this.touchStick.x;
      frame.moveZ += this.touchStick.y;
      const on = new Set([...this.fingers.values(), ...this.touchTapped]);
      this.touchTapped.clear();
      const edges = this.touchEdges.update(new Set([...on].filter((b) => TOUCH_EDGES.has(b))));
      if (on.has('sprint')) frame.sprint = true;
      if (on.has('tackle')) frame.tackle = true;
      if (edges.has('handball')) frame.handball = true;
      if (edges.has('switchPlayer')) frame.switchPlayer = true;
      const kickNow = on.has('kick');
      frame.kickHeld = frame.kickHeld || kickNow;
      if (kickNow) this.kickWasHeld.add('touch');
      else if (this.kickWasHeld.has('touch')) {
        frame.kickReleased = true;
        this.kickWasHeld.delete('touch');
      }
    }

    // -------------------------------------------------------------- gamepad
    const pads = typeof navigator !== 'undefined' && navigator.getGamepads
      ? navigator.getGamepads()
      : [];
    // Pick the Nth *connected* pad. The raw getGamepads() array routinely has
    // holes / null entries (e.g. phantom slots on Windows), so indexing it by
    // slot directly can pick nothing even with a controller attached.
    const connected = Array.from(pads).filter((p): p is Gamepad => !!p && p.connected);
    const padIndex = slot;
    const pad = connected[slot];
    if (pad && pad.mapping && pad.mapping !== 'standard' && !this.warnedNonStandard.has(pad.id)) {
      this.warnedNonStandard.add(pad.id);
      // eslint-disable-next-line no-console
      console.warn(`[input] gamepad "${pad.id}" reports mapping="${pad.mapping}" — button indices may not match the standard layout`);
    }
    if (pad && pad.connected) {
      const stick = applyDeadZone(pad.axes[GAMEPAD_AXES.moveX] ?? 0, pad.axes[GAMEPAD_AXES.moveY] ?? 0);
      frame.moveX += stick.x;
      frame.moveZ += stick.y;
      const aim = applyDeadZone(pad.axes[GAMEPAD_AXES.aimZ] ?? 0, 0);
      if (aim.x !== 0) frame.aimZ = aim.x; // a pad lying on the desk does not take the keys' place

      const prev = this.padButtonsPrev[padIndex] ?? [];
      const now = pad.buttons.map((b) => b.pressed);
      this.padButtonsPrev[padIndex] = now;
      if (now.some(Boolean) || stick.x !== 0 || stick.y !== 0) this.device = 'gamepad';

      for (const [idxStr, action] of Object.entries(GAMEPAD_BUTTONS)) {
        const idx = Number(idxStr);
        const down = now[idx] ?? false;
        const wasDown = prev[idx] ?? false;
        switch (action as GameAction) {
          case 'kick':
            frame.kickHeld = frame.kickHeld || down;
            if (this.padKickHeld[padIndex] && !down) {
              frame.kickReleased = true;
              this.padKickHeld[padIndex] = false;
            }
            if (down) this.padKickHeld[padIndex] = true;
            break;
          case 'sprint':
            frame.sprint = frame.sprint || down;
            break;
          case 'tackle':
            frame.tackle = frame.tackle || down;
            break;
          case 'handball':
            if (down && !wasDown) frame.handball = true;
            break;
          case 'switchPlayer':
            if (down && !wasDown) frame.switchPlayer = true;
            break;
          case 'bounce':
            if (down && !wasDown) frame.bounce = true;
            break;
          case 'pause':
            if (down && !wasDown) frame.pause = true;
            break;
          case 'confirm':
            if (down && !wasDown) frame.confirm = true;
            break;
          case 'back':
            if (down && !wasDown) frame.back = true;
            break;
          case 'camera':
            if (down && !wasDown) frame.camera = true;
            break;
          case 'toggleMarkers':
            if (down && !wasDown) frame.toggleMarkers = true;
            break;
          case 'replay':
            if (down && !wasDown) frame.replay = true;
            break;
          case 'moveUp':
            if (down) frame.moveZ -= 1;
            break;
          case 'moveDown':
            if (down) frame.moveZ += 1;
            break;
          case 'moveLeft':
            if (down) frame.moveX -= 1;
            break;
          case 'moveRight':
            if (down) frame.moveX += 1;
            break;
        }
      }
    }

    const mag = Math.hypot(frame.moveX, frame.moveZ);
    if (mag > 1) {
      frame.moveX /= mag;
      frame.moveZ /= mag;
    }
    return frame;
  }

  connectedPads(): GamepadSnapshot[] {
    const pads = typeof navigator !== 'undefined' && navigator.getGamepads
      ? navigator.getGamepads()
      : [];
    return pads
      .filter((p): p is Gamepad => !!p && p.connected)
      .map((p) => ({ index: p.index, id: p.id, connected: true }));
  }

  /** Rumble a controller (if it supports it) and/or vibrate the device. */
  rumble(slot: number, strong: number, weak: number, durationMs: number): void {
    if (typeof window === 'undefined') return;
    // The same pad `poll` reads for this player: the raw list has gaps in it.
    const pads = navigator.getGamepads ? Array.from(navigator.getGamepads()) : [];
    const pad = pads.filter((p) => p?.connected)[slot];
    if (pad) {
      const actuator = (pad as Gamepad & { vibrationActuator?: { playEffect: (t: string, a: object) => Promise<unknown> } }).vibrationActuator;
      if (actuator?.playEffect) {
        actuator.playEffect('dual-rumble', {
          duration: durationMs,
          strongMagnitude: strong,
          weakMagnitude: weak,
        }).catch(() => undefined);
      }
    }
    if (this.isTouchDevice && 'vibrate' in navigator) {
      navigator.vibrate(Math.round(durationMs / 2));
    }
  }
}

export { TOUCH_BUTTONS };
