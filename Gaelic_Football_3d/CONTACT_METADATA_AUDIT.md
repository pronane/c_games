# Gaelic contact metadata audit (#692)

## Finding

For the nine name-matched GLB clips below, the shared manifest and
`assets/models/meshy_clips.json` contain different normalized contact
fractions. The columns have different origins: **neither is verified ball
contact**. Times are fraction × the respective metadata duration, rounded to
three decimals. They are clip-time estimates, not simulation deadlines,
rendered-frame indices, ball distances, or proof of physical contact.

| GLB clip | Pack event frame / (frames − 1) | Shared fraction (seconds) | Meshy heuristic fraction (seconds) |
|---|---:|---:|---:|
| `mz_hand_pass` | throw release 3 / 5 | 0.6000 (1.480) | 0.527 (1.300) |
| `mz_low_kick_pass` | ball contact 4 / 7 | 0.5714 (1.409) | 0.689 (1.700) |
| `mz_high_kick_pass` | ball contact 5 / 7 | 0.7143 (1.762) | 0.432 (1.066) |
| `mz_shoot_point` | ball contact 5 / 7 | 0.7143 (1.762) | 0.324 (0.799) |
| `mz_shoot_goal` | ball contact 4 / 7 | 0.5714 (1.409) | 0.514 (1.268) |
| `mz_catch_ground` | ball contact 3 / 5 | 0.6000 (1.180) | 0.780 (1.534) |
| `mz_catch_aerial` | ball contact 4 / 7 | 0.5714 (1.124) | 0.153 (0.301) |
| `mz_fist_pass` | throw release 3 / 5 | 0.6000 (1.180) | 0.034 (0.067) |
| `mz_fist_shoot` | ball contact 3 / 5 | 0.6000 (1.480) | 0.500 (1.234) |

The shared manifest also has nonnegative contact fractions for
`mz_bounce_solo`, `mz_leap_catch`, `mz_pick_up_aerial` and
`mz_pick_up_ground`, whereas the Meshy record uses -1. These are not included
in the numeric comparison. A sentinel does not prove an event is absent.

## Provenance and consumers

* `shared/arena_motion/manifest.py` chooses the owned Meshy clip when present,
  but `_normalize_events` takes the **game-pack move's** event frame and its
  frame count, falling back from `ball_contact` to `throw_release` or `shoot`.
  It divides by `frames - 1`, then `to_arena_motion_rows` can export the
  resulting time. It does not measure the selected clip's contact.
* `tools/add_meshy_clips.py` uses `sprite_forge/sforge/meshy_cli.py`'s
  `clip_events` on the source motion record. Depending on category and name,
  that heuristic selects a fastest foot or hand, or a high head; it has no
  ball geometry. For the low kick it records 0.689 and uses it when generating
  the action window. This is a motion proxy, not validated ball contact.
* The Gaelic renderer loads the generated `meshy_clips.h` action windows.
  `detectContacts` in `src/main.c` separately samples the loaded model's bones
  inside those windows to choose `actionContactClip` and a limb; action matcher
  metadata and row feature 23 are built from that detected clip time. Neither
  JSON fraction is directly read by this runtime detection path. The shared
  manifest generates the trajectory header, not that contact clock.
* Simulation action deadlines are canonical values in
  `game_apply_canonical_action_timing` in `src/game.c`. Presentation matching
  uses the simulation deadline to align an entry to its detected clip contact.
  The simulation remains authoritative; the metadata comparison does not
  justify changing release timing or possession.

## Candidate pose comparison

`python3 tools/contact_pose_compare.py` samples the shipped GLB's joint
channels at each fraction of the GLB animation duration. The following are
maximum left/right joint-centre displacements between the two samples, relative
to the pelvis, in metres. This uses the GLB joint hierarchy (excluding the
non-joint RootNode), not raylib's baked frame sampling or the runtime action
window. It has no ball or skin-surface geometry and cannot choose a correct
event; it only demonstrates that the candidates can represent different poses.

| Clip | Shared / Meshy sample (s) | Max hand displacement (m) | Max foot displacement (m) |
|---|---:|---:|---:|
| `mz_hand_pass` | 1.480 / 1.300 | 0.150 | 0.027 |
| `mz_low_kick_pass` | 1.409 / 1.700 | 0.148 | 0.969 |
| `mz_high_kick_pass` | 1.762 / 1.066 | 0.424 | 0.677 |
| `mz_shoot_point` | 1.762 / 0.799 | 0.261 | 0.838 |
| `mz_shoot_goal` | 1.409 / 1.268 | 0.230 | 0.255 |
| `mz_catch_ground` | 1.180 / 1.534 | 0.629 | 0.220 |
| `mz_catch_aerial` | 1.124 / 0.301 | 0.328 | 0.020 |
| `mz_fist_pass` | 1.180 / 0.067 | 0.926 | 0.050 |
| `mz_fist_shoot` | 1.480 / 1.233 | 0.717 | 0.163 |

## Decision and remaining evidence

Do **not** copy either fraction over the other or retime gameplay on this
comparison alone. The pack events and motion heuristic answer different questions;
replacing one could silently change other consumers of the shared manifest.
Before any behavior or metadata change, inspect both candidate clip times and
nearby frames with a consistent ball/limb reference, account for the renderer's
sampling and action-window mapping, compare actual event timing in a controlled
fixture, and obtain human review. The existing kick and kickout distance proxies
and single-frame pose parity are useful but do not establish continuous contact
or settle all nine cases. Real-device 30-player performance remains outstanding.

`python3 tools/motion_coverage.py` emits the full current inventory; the table
above is a snapshot, not a coverage or correctness gate. `make test` runs the
provenance regression test in `tests/contact_provenance_tests.py`.
