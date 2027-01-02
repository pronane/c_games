# Hurling motion corpus coverage (#702, requirement AC1)

Coverage of the shipped Hurling motion corpus against the #702 lifecycle
list, with the missing items enumerated. **No motion was authored for this
report** — every number is measured from the shipped assets
(`Hurling_3d/assets/clips.json`, `Hurling_3d/assets/hurler_*.motion.json`,
`shared/arena_motion/manifests/hurling.manifest.json`). The deterministic
cross-check is `sprite_forge/tools/test_hurling_corpus.py` (runs in CI).

## What the game draws at contact (updated 24 December 2026)

The clips below are the body. Since 24 December the game itself puts the hurley and the ball together on top of them, and
`make test-motion-model` measures the result on the model that ships and fails if a limit is passed.

| Action | How it is played | Hurley to ball at contact | Limit |
|---|---|---|---|
| Strike from the hand | Ball thrown up from the free hand, struck as it drops | 2 cm; 59 cm clear in the backswing | 12 cm; at least 30 cm |
| Puck-out | The same, thrown higher | 0 cm; 68 cm clear | 12 cm; at least 30 cm |
| Free, 65, penalty | Lifted with the hurley, tossed off it and struck (guide rule 2.5) | 2 cm; 61 cm clear | 12 cm; at least 30 cm |
| Sideline cut, pull on the ground | Off the grass, standing beside it | 5 cm | 12 cm |
| Lift | Hurley under the ball, both hands on it | 11 cm | 12 cm |
| Solo | Ball hops on the flat of the hurley | 9 cm | 12 cm |
| Hand pass | Slapped with the open palm | 0.30 s after he starts | ball must leave the hand first |
| Hook, block-down, tackle | Settled when the hurley arrives | 5, 6, 22 cm from its mark | 25 cm |
| High ball, caught | Up off one foot or both (`shared/arena_motion/jump_arc.h`), free hand to the ball | hand within 26 cm at worst | 35 cm |
| High ball, broken down | The same leap, with the hurley going up to it | 25 cm at worst | 35 cm |
| Shoulder | Run stride for stride, both leaning in; the hit tips the carrier's upper body the other way | shoulder joints within 36 cm (they are not the outside of the arm) | 45 cm |
| Catch, in play | The free hand goes out to meet it, the palm to the ball, and brings it in to the chest; he opens his body to a pass | wrist to ball 9.5 cm: the ball is in the palm | 11 cm |
| Lift, in play | The ball lies where it is; the hurley reaches it, rolls it back and lifts it | ball moves 8 cm as he bends | 30 cm |
| Hand to hurley, in play | The free hand carries it out in the open palm and drops it on | 1 cm jump | 5 cm |
| Goalkeeper's save | Steps or dives, hurley to the ball's path | 2 to 10 cm | 35 cm |

Still hand-made rather than captured: the hook, block and tackle body (`block_hook`), the hand pass, and the dive, which is the
standing pose tipped over at the feet. There is no captured take of a hurler in the corpus.

Two layers exist:

* **game layer** — `assets/clips.json` (16 clips) + the runtime sidecar
  `hurler_{home,away,squad}.motion.json` (14 actions) consumed by the game.
* **library layer** — `shared/arena_motion/manifests/hurling.manifest.json`
  (21 Meshy-provenance clips with root-trajectory tables).

## Backpedal candidate (owned source; not shipped)

An owner-generated Meshy backpedal candidate exists at
`sprite_forge/motion_library_owned/mz_hurling_backpedal.json`, with its
`.bvh` and `.fbx` sources under
`sprite_forge/motion_library_owned/src/meshy/hurling_full/`. Its metadata
marks it as looping and gives a duration of 0.6667 s. The import reports a
canonical cycle of 0.600–1.267 s at 30 fps and `cycle_mismatch=0.6109`.
That mismatch is reported evidence, not an acceptance threshold.

The candidate is absent from `Hurling_3d/assets/clips.json`, all three
runtime motion sidecars, and the shared Hurling manifest. It has not been
integrated into the shipped runtime; source availability alone does not
establish runtime coverage or acceptable loop closure. Validate fit and loop
closure before considering integration.

## Lifecycle coverage (#702 requirement 3)

| required | game layer | library layer | contact annotation |
|---|---|---|---|
| ground strike | `strike_ground` | `ground_strike`, `free` | sidecar `ground_kick`/`free_kick`: hurley_bas frame 9 / 0.300 s |
| overhead strike | `strike_overhead` | `strike` | sidecar `kick`: hurley_bas frame 17 / 0.567 s |
| solo on hurley | `solo_run` | `solo` | **missing** (action `solo` contact=none; clip contact_s=null) |
| jab / lift | `pickup_flick` | `lift` | **missing at action level** (`pickup` contact=none; clip contact_s=0.400) |
| hand-pass | `handpass` | `hand_pass` | sidecar `handpass`: hand frame 9 / 0.300 s |
| catch high | `catch_high` | `catch` | **missing at action level** (`catch` contact=none; clip contact_s=0.462) |
| puck-out | `puckout` | `puckout` | sidecar `kickout`: hurley_bas frame 36 / 1.200 s |
| shoulder | `shoulder_charge` | `shoulder` | **missing at action level** (`trip` contact=none; clip contact_s=0.360) |
| hook / block | `block_hook` | `hook`, `block` | sidecar `hook`: hand_reach frame 11 / 0.367 s |
| get-up | `get_up` | `get_up` | n/a (clip contact_s=null) |
| celebrate | `celebrate` | `celebrate_point`, `celebrate_goal` | n/a |

Also shipped: `idle`, `jog`, `sprint`, `hit_react`, `knocked_down` (game) and
`idle`, `walk`, `run`, `sprint`, `sidestep`, `fall`, `hit` (library).

## Trajectory coverage (requirement 1)

All 21 library clips carry versioned root-trajectory tables
(`root_trajectory.space = facing_root_xz`, `times_s` + `samples[].offsets_xz`)
with `root_motion` classes:

* `in_place` (disp 0.0–0.034 m): `idle`, `solo`, `hand_pass`
* `authored_planar` (disp 0.05–2.8 m): the remaining 18, incl. locomotion
  `walk` 1.45 m, `run` 2.8 m, `sprint` 1.86 m.

**Missing:** a hurling 24-dim motion-features table (the Arena Motion
`AM_DIMENSIONS` contract; `arena-fc/Data/clips/motion_features.json` and
`aussies_rules_3d/public/assets/afl_motion_features.json` have theirs,
Hurling has none). The game layer (`clips.json`) carries no trajectory table
at all — root motion lives only in the GLB channels.

## Contact coverage (requirement 2)

Sidecar actions (all three sidecars agree; `test_hurling_corpus.py` pins it):

* 7 of 14 actions annotated: `free_kick`, `ground_kick` (hurley_bas),
  `handpass` (hand, L_hand), `head_hit` (head_reach, head), `hook`
  (hand_reach, L_hand), `kick`, `kickout` (hurley_bas). Every annotation is
  internally consistent: `contact_time_s == contact_frame / 30` exactly.
* 7 of 14 unannotated (contact=none): `catch`, `dive`, `fall`, `pickup`,
  `solo`, `tackle`, `trip`.
* Ball model pinned: `radius_m` 0.0365 (= `GAME_BALL_REST`), `clearance_m`
  0.012.

**The strike from the hand and the puck-out** keep the stride and hips of the batting take (124_07) and take the back, arms and
hurley from the downswing of the ground strike (64_03), with the wrists cocked at the top. The batting take on its own met the
ball at 0.90 m on a level swing; the hurley now meets it at 0.48 m, knee height, on the way down (GAA Learning, "Striking from
the hand"). See `hurling_swing` in `tools/hurling_clips.py`.

**Open deltas between the two shipped metadata layers** (report-only; the
owner decides which is authoritative — nothing was changed):

| clip | clips.json contact_s | sidecar action contact_s | delta |
|---|---|---|---|
| `strike_ground` | 0.342 | 0.300 (`ground_kick` f9) | +0.042 |
| `strike_overhead` | 0.600 | 0.567 (`kick` f17) | +0.033 |
| `handpass` | 0.360 | 0.233 (`handpass` f7) | +0.127 |
| `puckout` | 1.326 | 1.200 (`kickout` f36) | +0.126 |
| `block_hook` | 0.320 | 0.367 (`hook` f11) | −0.047 |

## Missing items (reported, not fabricated)

1. solo contact annotation (hurley–sliotar at the solo balance) — no
   shipped metadata in either layer.
2. action-level contacts for `catch` / `pickup` / `tackle` / `dive` / `trip`
   (their clips already carry `contact_seconds`; the actions do not).
3. the clip-vs-sidecar contact-time deltas above (5 clips).
4. hurling 24-dim motion-features table (`AM_DIMENSIONS` contract).
5. continuous video of solo / ground + overhead strike / lift / hook
   (#702 AC2 — needs rendering + human acceptance of the footage).
6. headless validation extension: plant quality, knee inversion and
   hurley–sliotar distance bounds. `make test-motion-model` now measures
   two-hand grip, arm length, elbow clearance and bend, contact timing against the sim release, presentation plant
   slip versus the authored clip, and newly introduced knee inversions on
   ground strike, overhead strike, puck-out, free, lift, solo, hook and
   block. Missing sidecar contacts stay missing.
7. AI disposal wind-up for non-human players (requirement 4).
8. GPU / real-device impact measurement (#702 AC4).
9. human review acceptance (#702 AC5).
10. visual A/B against reference stills/footage on identical camera paths
    (requirement 6; owner-gated, references stay private).
11. backpedal is available only as an owned source candidate; runtime
    integration and loop-fit validation remain open.

## Deterministic tests

`python3 sprite_forge/tools/test_hurling_corpus.py` asserts: the lifecycle
matrix above (every required row maps to shipped clips in both layers), the
trajectory-table invariants (finite, monotonic `times_s`, `in_place ⇒ disp
≤ 0.05 m`, provenance + `clip_sha256` on every library clip), the sidecar
contact consistency (`contact_time_s == contact_frame / fps`, bones and
kinds within the documented vocabulary), and the corpus counts this report
describes (16 game clips, 14 actions, 21 library clips). CI:
sprite-forge-tests.yml.
