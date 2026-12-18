# Motion vocabulary (#922) — canonical action / contact / socket contract

Machine-readable source of truth: **`shared/arena_motion/motion_vocabulary.json`**
(`sforge.motion_vocabulary/1`). Per-sport mapping manifests:
**`shared/arena_motion/sport_maps/{gaelic,hurling,aussie}.json`** (`sforge.sport_map/1`).
Enforcement: `python3 tools/check_motion_vocabulary.py` (runs in the
*Sidecar conformance (#923)* CI job).

This is a **data contract, not a merger of sport rules**. It names things —
actions, contact kinds, landmarks, sockets — and their semantics. Sport laws,
scoring and simulation outcomes must never appear in shared motion metadata
(the validator scans for law-ish key fragments and fails on hits).

## Concepts

| Layer | What it holds | Example |
|---|---|---|
| **Vocabulary** | canonical IDs, families, aliases, deprecations, conventions | `hurley_bas` (code 5), alias `hurley` |
| **Sport map** | per-sport data: canonical ID → clip/rig bone/socket | hurling `kick` → clip `strike_overhead`, contact `hurley_bas` |
| **Sidecar** | per-clip measured facts (frames, contacts, provenance) | `contact_frame: 18` |

The maps are **data, not parser conditionals**: a game or tool loads the JSON
and looks up names; no consumer hard-codes sport branches or numeric joint
indexes. Numeric contact codes (0–5) are the legacy C mapping and live in the
vocabulary as `code` fields.

## Actions

Three groups: `locomotion` (idle/walk/jog/sprint/turn/stop), `shared_ball`
(the 15 game actions shared today: bounce, catch, dive, fall, free_kick,
ground_kick, handpass, head_hit, hook, kick, kickout, pickup, solo, tackle,
trip), `aussie_specific` (mark, ruck, spoil — declared without requiring
clips; a sport implements a subset). Aliases resolve to canonical IDs:
`handball → handpass`, `puck_strike → kick`. Action names are labels; the
same label maps to different clips per sport (that is what the map is for).

## Contact kinds

`none` (0), `foot` (1), `hand` (2), `hand_reach` (3), `head_reach` (4),
`hurley_bas` (5). Alias: `hurley → hurley_bas` (the C reader has always
accepted it; the exporter validator now mirrors the C mapping exactly).
Deprecated: `hurley_speed → hurley_bas` — **rejected with a migration hint,
never silently rewritten**.

Missing contact data is explicit and is never fabricated:
`contact_frame: -1` **exactly when** `contact: "none"` (any other frame with
`none`, or `-1` with a real contact, is rejected); `contact_time_s`/`contact_bone`
absent or empty.

## Landmarks and sockets

Canonical landmarks (pelvis, head, hand_l/r, foot_l/r, ball_l/r, hurley) with
rig aliases (`L_hand → hand_l`, `R_hand → hand_r`, …) because rigs differ —
the hurler rig uses `L_hand`/`R_hand`, the gaelic rig `hand_l`/`hand_r`.
Numeric joint indexes are rig-local and must never appear in shared metadata.

Socket roles: `ball_carry`, `ball_palm`, `oval_ball_carry`, `helmet`,
`hurley_grip`, `hurley`. A rig that lacks a declared socket records its
absence explicitly (empty list/absent key) — `missing_socket` fixture proves
absence is data too. An unknown role (`invalid_socket` fixture) is rejected
by the vocabulary validator while readers stay deterministic (documented
tolerant fallback).

## Units and conventions

Metres, seconds, clip-relative frames at the clip's fps; y-up right-handed.
`start_s < end_s`; `rate` is playback rate used verbatim (no hidden scaling).

## Evolution and migration

`accepted_schemas` pins the schema IDs consumers accept. Rules:
1. aliases resolve and are accepted;
2. deprecated values are rejected with the replacement named;
3. unknown **optional** fields are preserved and tolerated;
4. unknown **required** versions/IDs are rejected;
5. bump `vocabulary_version` on any semantic change.

`tools/check_motion_vocabulary.py` tests all five (alias resolution, deprecation
hint, `unknown_optional.json` tolerance, `bad_version.json` rejection).

## Adding a sport

1. Add `shared/arena_motion/sport_maps/<sport>.json` (copy the nearest map).
2. Declare only what exists: rig bones (canonical → native), sockets
   (required flags), actions (canonical ID → clip + contact kind).
3. Run `python3 tools/check_motion_vocabulary.py` — it validates the map
   against the vocabulary and against the exporter seed tables (drift guard).
4. Do not invent contacts, sockets or bones; absent = explicit.

See also: `sprite_forge/MOTION_SIDECAR_SCHEMA.md` (sidecar file format),
`docs/sidecar/ADDING_FOURTH_SPORT.md` (sidecar-level onboarding),
`tests/fixtures/sidecar_conformance/README.md` (fixture corpus).
