// Optional Gamepad API mapping for an XInput-style pad (EasySMX and similar).
// Standard mapping: 0 = A, 1 = B, 9 = Start. Menus work without a pad.

export type PadAction = "select" | "back" | "pause" | "up" | "down" | "left" | "right";

export type PadSnapshot = {
  select: boolean;
  back: boolean;
  pause: boolean;
  up: boolean;
  down: boolean;
  left: boolean;
  right: boolean;
};

const EMPTY: PadSnapshot = {
  select: false,
  back: false,
  pause: false,
  up: false,
  down: false,
  left: false,
  right: false,
};

function pressed(pad: Gamepad, index: number) {
  const b = pad.buttons[index];
  return !!b && (b.pressed || b.value > 0.5);
}

/** Read the first connected pad. Missing API or no pad returns all-false. */
export function readPad(pads: (Gamepad | null)[] | null | undefined = typeof navigator !== "undefined" ? navigator.getGamepads?.() : null): PadSnapshot {
  if (!pads) return EMPTY;
  const pad = [...pads].find((p) => p && p.connected);
  if (!pad) return EMPTY;
  const axisX = pad.axes[0] ?? 0,
    axisY = pad.axes[1] ?? 0;
  return {
    select: pressed(pad, 0),
    back: pressed(pad, 1),
    pause: pressed(pad, 9),
    up: pressed(pad, 12) || axisY < -0.55,
    down: pressed(pad, 13) || axisY > 0.55,
    left: pressed(pad, 14) || axisX < -0.55,
    right: pressed(pad, 15) || axisX > 0.55,
  };
}

/** Rising edges since the previous snapshot. */
export function padEdges(now: PadSnapshot, previous: PadSnapshot): PadAction[] {
  const actions: PadAction[] = [];
  (["select", "back", "pause", "up", "down", "left", "right"] as PadAction[]).forEach((k) => {
    if (now[k] && !previous[k]) actions.push(k);
  });
  return actions;
}

export const EMPTY_PAD = EMPTY;
