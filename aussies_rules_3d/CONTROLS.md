# Controls — every device, one game

Aussie Rules 3D uses a single device-agnostic action layer
(`src/input/mappings.ts`): keyboard, mouse, gamepads and touch all resolve to
the same game actions, so the game plays identically everywhere.

## Keyboard

| Key | Action |
|---|---|
| **W A S D** / Arrow keys | Move |
| **Space** (hold & release) | Kick — hold for power; in a set shot, hold to run in and let go to kick |
| **E** | Handball |
| **F** | Tackle; at a ball-up, leap for the tap |
| **Shift** | Sprint |
| **Q** or **Tab** | Switch player (defence) |
| **B** | Bounce the ball |
| **Z / X** | Bend a set shot (left / right) |
| **C** | Cycle camera (broadcast → wing → chase → aerial → tactical) |
| **V** | Toggle player rings / markers |
| **R** | Instant replay |
| **Esc** | Pause / back |

## Gamepad (standard mapping — Xbox / PlayStation / Switch Pro / Stadia)

| Button | Action |
|---|---|
| **Left stick** / **D-pad** | Move |
| **Right stick (X)** | Set-shot aim (bends the shot) |
| **A / Cross** | Kick (hold to charge) |
| **B / Circle** | Handball |
| **X / Square** | Tackle / contest |
| **Y / Triangle** | Switch player |
| **LB / L1** | Bounce |
| **RB / R1** or **RT / R2** | Sprint |
| **Start / Options** | Pause |
| **L3 / R3** | Cycle camera |
| **Back / Select** | Menus: back. When paused: back to the match |
| **Left stick (Y)** / **D-pad** (in menus) | Move focus between buttons |
| **A / Cross** (in menus) | Select the focused menu button |
| **Left / right** (in menus) | Change the setting that is chosen |
| **B / Circle** (in menus) | Back to the previous screen |

Rumble is supported on controllers that expose the standard vibration actuator
(tackles, goals). Any browser-standard gamepad works — no setup needed.

## Touch (phone, tablet, touchscreen laptops)

| Control | Action |
|---|---|
| **Left half of the screen** — virtual stick | Move |
| **KICK** (hold & release) | Kick / set shot |
| **HAND** | Handball |
| **TACKLE** | Tackle / contest |
| **SPRINT** | Sprint |
| **SWITCH** | Switch player |

The touch UI appears automatically on touch devices; buttons are large,
thumb-friendly and safe-area aware. The device vibrates on big hits.

## Changing keys

Controls screen: choose a key in the keyboard list, then press the new one. If that key was in use, the two
swap. "Standard keys" puts everything back. Esc, Enter and Backspace stay as they are for the menus. Your
keys, and your match settings, are kept in this browser.

Prompts during a match name the control for whatever you used last: keyboard, gamepad or touch.

## One player

One person plays at a time. The input layer can read a second gamepad, but a match does not use it yet.

## Tests

`tests/input.spec.ts` covers the maps, dead zones and touch layout. `tests/controls.spec.ts` covers what happens
to a press: a tap shorter than a frame counts, a held button acts once, a finger that slides off a button lets
go of it, losing the window drops a held kick, and new keys and saved settings survive a visit.
