# Hurling motion sidecar consumption (#920)

Hurling 3D loads the Sprite Forge `<model>.motion.json` sidecar adjacent to
the model selected by `--model` (e.g. `assets/hurler_home.glb` →
`assets/hurler_home.motion.json`) and applies its asset-derived values over
the compiled-in tables. Schema: `sprite_forge/MOTION_SIDECAR_SCHEMA.md`
(`sforge.motion_sidecar/1`).

## Value precedence

```
legacy .grip override  >  motion sidecar  >  compiled-in tables
```

Hurling ships **no legacy `.grip` files** today. The precedence is specified
now so that any future legacy override keeps Gaelic's documented rule
("sidecar first, `.grip` still overrides"). The two live layers are pinned by
`Hurling_3d/tests/motion_sidecar_tests.c`: a validated sidecar overrides the
compiled-in tables **as a whole**, and a missing/invalid sidecar keeps the
**complete** compiled-in fallback — never a partial application.

## Constant audit (issue item 1)

| Constant | Class | Source when sidecar present |
|---|---|---|
| action segments (start/end), playback rate | asset-derived | `actions[].start_s/end_s/rate` |
| action contact kind + frame + time + bone | asset-derived | `actions[].contact/contact_frame/contact_time_s/contact_bone` |
| foot-contact phases / authored contact lookup | asset-derived | `clips[].foot_contacts` + `actions[].contact_frame` (detectContacts) |
| ball clearance (grip gap) | asset-derived | `ball.clearance_m` |
| ball radius | **simulation-owned** | must equal the game's `GAME_BALL_REST` (0.0365) or the sidecar is rejected |
| strike/puck/release timing and outcomes | **simulation-owned** | unchanged; `game_set_action_timing` receives asset-derived contact timing but rules/physics stay authoritative |
| stride curve (scale max, speed min/ref) | presentation | `stride_limit` (hurling sidecars carry none → compiled-in GA_LEG curve) |
| finger joint indexes (grip wrap) | rig asset | hurler rig has no finger joints — sidecars with `rig.fingers_indexes` are rejected as wrong-rig |
| hurley/helmet/ball socket bones | asset-derived | `sockets[]` (validated against the rig; used by grip/attachment code) |
| action→clip mapping, clip windows | presentation + asset | `actions[].clip` validated against the game clip table and the loaded GLB |

## Validation pipeline (`src/motion_meta.c` + `loadHurlingMotionSidecar`)

Strict, deterministic, **atomic** (build-then-commit; on any failure the
complete compiled-in fallback stands and the reason is logged once per load):

1. sidecar present next to the model (`sidecar absent: …`);
2. shared strict reader `motion_sidecar_load` — parse, required fields,
   finites, numeric ranges, content hash (malformed/schema/range/integrity);
3. `sport` is `hurling`;
4. provenance matches the selected model (`source_glb` basename +
   `source_sha256` of the GLB) — a sidecar cannot move between models;
5. ball radius equals the game ball (simulation owns the ball);
6. no finger-index data (hurler rig fact);
7. action names resolve in the game action vocabulary (incl. `block`);
8. clips resolve in the game clip table (and exist in the loaded GLB);
9. `contact_frame` is `-1` exactly when `contact` is `none` — missing contact
   stays missing, never fabricated; frames carry a `contact_time_s` and a
   resolvable contact bone;
10. every socket/contact bone resolves to a hurler-rig bone (canonical names
    `hand_l/hand_r/foot_l/foot_r/pelvis/head/hurley/ball_*` plus the
    `L_hand`-style rig aliases from `shared/arena_motion/motion_vocabulary.json`);
11. rows lie inside the loaded clip length and contact frames inside the
    action window (model-dependent gates in `main.c`).

Diagnostics name the model and the failing field, e.g.
`assets/hurler_home.glb: action "phantom_kick" is not a known game action`.

## Determinism

`Hurling_3d/tests/sidecar_sim_invariance_tests.c` runs a fixed-seed 600-tick
match with and without applied sidecar metadata (including a deliberately
mutated presentation set) and requires identical `game_state_hash` streams,
while proving the presentation surface itself does change. The AME adapter
(`src/motion_bridge.c`) receives sidecar contact times/durations through
`hurling_motion_apply_meta` — presentation only.

## Fixtures

`Hurling_3d/tests/data/motion_sidecar/`: valid (shipped `assets/hurler_home`),
absent, unsupported version, malformed, hash mismatch, unknown action,
missing bone, out-of-range. `tests/motion_sidecar_tests.c` runs the matrix and
asserts the diagnostics and the no-partial-application contract.

## Not claimed

Visual acceptance for plant/hurley/sliotar contact is **not** claimed here —
human visual review is recorded separately (see
`docs/sidecar/VISUAL_CAPTURE_RECIPES.md`). No shipped squad/model is replaced.
