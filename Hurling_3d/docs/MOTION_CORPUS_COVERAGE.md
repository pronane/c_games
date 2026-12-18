# Hurling motion corpus coverage (#702, requirement AC1)

Coverage of the shipped Hurling motion corpus against the #702 lifecycle
list, with the missing items enumerated. **No motion was authored for this
report** — every number is measured from the shipped assets
(`Hurling_3d/assets/clips.json`, `Hurling_3d/assets/hurler_*.motion.json`,
`shared/arena_motion/manifests/hurling.manifest.json`). The deterministic
cross-check is `sprite_forge/tools/test_hurling_corpus.py` (runs in CI).

Two layers exist:

* **game layer** — `assets/clips.json` (16 clips) + the runtime sidecar
  `hurler_{home,away,squad}.motion.json` (14 actions) consumed by the game.
* **library layer** — `shared/arena_motion/manifests/hurling.manifest.json`
  (21 Meshy-provenance clips with root-trajectory tables).

## Lifecycle coverage (#702 requirement 3)

| required | game layer | library layer | contact annotation |
|---|---|---|---|
| ground strike | `strike_ground` | `ground_strike`, `free` | sidecar `ground_kick`/`free_kick`: hurley_bas frame 9 / 0.300 s |
| overhead strike | `strike_overhead` | `strike` | sidecar `kick`: hurley_bas frame 17 / 0.567 s |
| solo on hurley | `solo_run` | `solo` | **missing** (action `solo` contact=none; clip contact_s=null) |
| jab / lift | `pickup_flick` | `lift` | **missing at action level** (`pickup` contact=none; clip contact_s=0.400) |
| hand-pass | `handpass` | `hand_pass` | sidecar `handpass`: hand frame 7 / 0.233 s |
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
   hurley–sliotar distance bounds (requirement 5; the existing
   `test-motion-model` chain covers Gaelic only).
7. AI disposal wind-up for non-human players (requirement 4).
8. GPU / real-device impact measurement (#702 AC4).
9. human review acceptance (#702 AC5).
10. visual A/B against reference stills/footage on identical camera paths
    (requirement 6; owner-gated, references stay private).

## Deterministic tests

`python3 sprite_forge/tools/test_hurling_corpus.py` asserts: the lifecycle
matrix above (every required row maps to shipped clips in both layers), the
trajectory-table invariants (finite, monotonic `times_s`, `in_place ⇒ disp
≤ 0.05 m`, provenance + `clip_sha256` on every library clip), the sidecar
contact consistency (`contact_time_s == contact_frame / fps`, bones and
kinds within the documented vocabulary), and the corpus counts this report
describes (16 game clips, 14 actions, 21 library clips). CI:
sprite-forge-tests.yml.
