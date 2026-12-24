# Gaelic motion matching

`../shared/arena_motion/` is the reusable C99 matching core. Gaelic's adapters
use it without changing `arena-fc`. The live gait path picks an entry frame of
the already-selected idle, jog, run, sidestep or carry clip. The action path
matches entries for **handpass, solo, kick, free kick, kickout and ground
kick**, using the existing dedicated clips only. It does not select between
alternative actions or create new motion. The production path and its fallbacks
are described below in [Production path](#production-path).

For each action, startup detects the contact time and limb as before, and bakes
pre-contact entry frames with foot positions and velocities, action, carried-ball
and detected limb tags, and remaining clip time to contact. A search runs when
an action is first observed while in possession. It hard-filters action, clip,
ball state and limb, and accepts only entries whose wind-up can reach the same
authoritative deadline at 0.5–1.8 times the authored speed. If fewer than 0.13 s
remain, metadata is missing, or no compatible row exists, the original action
animation is used. The matcher also rejects entries whose unblended XZ foot
position error is worse than the original selector at that instant. This is a
conservative proxy, not a guarantee of visual quality or low foot sliding.
Playback aligns the selected contact frame to the existing rules-engine clock; interruption or a new action clears the plan. Solo's rules
counter is reset immediately when the action starts; its detected contact time
is used for visual toe contact, **not** as a new gameplay event.

The source GLB's horizontal root motion is stripped (`in_place`). By default,
Gaelic enables the full 24-dimensional `am_init` weights and builds 0.2/0.4/0.6 s
trajectory queries via `am_build_features` (`mm_search_trajectory`) for gait
transitions, without fabricating root trajectories on `in_place` GLB rows (which
retain zero trajectory features so selection on the shipped GLB stays identical
while authored-trajectory rows/tests exercise the live path). Pass
`--no-trajectory-match` to disable trajectory weights (`8..23`) and fall back to
8-dim foot-only `mm_search` for A/B comparisons.
Six actions use the action matcher; catch, pickup, bounce, tackle and fall are
trigger-resolved and stay on the ordinary selector, because the rules resolve
them without a deadline to synchronise (see
[Which actions use the entry search](#which-actions-use-the-entry-search)).
The ordinary selector can select one of nine Meshy mappings by default, or the
legacy clip with `--no-meshy` or a missing optional clip. Startup derives action
timings from the selected clips; contact and gameplay equivalence still need
review. Keeper actions and paired interactions are not motion-matched.

## Production path

The shipped game runs one path, in this order. Everything after "rules step" is
presentation: it reads the simulation and never writes back to it.

Six actions are matched: handpass, solo, kick, free kick, kickout and ground
kick. Catch, pickup, bounce, tackle and fall are trigger-resolved, bounce and
fall are not matched at all, and keeper actions and paired interactions are out
of scope.

| stage | what runs | where |
|---|---|---|
| rules step | `game_update_two` moves players, resolves possession, decides the action and its `action_time` | `src/game.c` |
| action observed | the frontend sees a new `GAME_ACT_*` on the drawn player and asks the matcher for an entry | `src/main.c` |
| metadata | baked per-clip contact time, limb, foot state and remaining time to contact | `motionActions[]` in `src/main.c`, filled by `src/motion_cache.c` |
| entry search | hard filter on action, clip, ball state, limb; accept only wind-ups that reach the rules' deadline at 0.5–1.8× authored speed; reject worse unblended foot error than the ordinary selector | `shared/arena_motion/` |
| playback | the chosen entry's contact frame is aligned to the same deadline; interruption or a new action clears the plan | `src/motion_match.c` |
| self-check | `motion_headless`: coverage, plan-selected, deadline reached, ball/possession/event bit-identical with the matcher on and off | `tools/motion_headless.c` |
| presentation corrections | contact IK (hand/ball, toe/ball) and the support-foot hold, applied after the drawn pose | `src/contact_ik.c` |
| draw | the pose, ball and limb the gates measure | `src/main.c`, `src/release_visual.c` |

Ball flight and bounce are not duplicated in the game: they are the shared
model in [`../shared/sports_core/ball_physics.c`](../shared/sports_core/ball_physics.c),
specified in its header and checked against recorded vectors by two independent
implementations ([`BALL_PHYSICS.md`](../shared/sports_core/BALL_PHYSICS.md)).
The model moves the ball; the rules still decide possession, scores and legality.

### Fallback matrix

Every row is a path the game takes today, not a plan. The toggle column names
the switch that forces it, which is also how each row is A/B'd.

| condition | what happens instead | toggle / evidence |
|---|---|---|
| matcher off | the ordinary selector draws the action; contact timing comes from the selected clip | `--no-motion-match`; headless `matched=0` |
| trajectory features off | 8-dim foot-only `mm_search` instead of the 24-dim `mm_search_trajectory` | `--no-trajectory-match` |
| contact metadata missing | the original action clip is drawn, with no deadline alignment | `action_coverage … meta=0` fails `make test-motion-model` |
| no compatible row | the original action animation is drawn (fewer than 0.13 s left, or nothing fits the filters) | headless `matched` count |
| optional Meshy clip missing | the legacy clip is drawn | `--no-meshy` |
| trigger-resolved action (catch, pickup, bounce, tackle, fall) | ordinary selector by design: the rules resolve these at contact time 0, so there is no wind-up to stretch | `action_coverage` does not require metadata for them |
| action interrupted or replaced | the plan is dropped and no retime carries over | headless interruption check |
| presentation correction off | the raw drawn pose is used; the gap goes up, the rules are unchanged | `GF_NO_CONTACT_IK=1`; documented in [Support-foot hold](#support-foot-hold-presentation-only-gf_no_contact_ik) |
| presentation root path off | the body stays on the simulation root | `GF_NO_ACTION_PATH=1` |
| cache stale or absent | the `.gfmotion` cache is rejected and the model is sampled at load instead; a v3 cache read by v5 is a hard reject, not a silent reinterpretation | `--bake-motion`, `motion_cache.h`, `AM_CACHE_VERSION` |

## Action root path (presentation only)

The retarget strips each clip's horizontal root motion (`in_place`), so every
action clip reports 0.00 m of pelvis travel even though the source record walked
through the action: 0.59 m for the kick, 1.49 m for the free kick, 2.15 m for the
kickout, 0.05 m for a catch. Drawing the in-place clip therefore slides the body
away from the position the simulation gave that player, and the foot that plants
is never where the rules engine believes the player is standing.

Nothing is fabricated to fix that. The Meshy records in
`sprite_forge/motion_library_owned/mz_gaelic_*.json` carry a root `pos` channel
per key, and `tools/gen_action_root_path.py` turns it into
`src/gaelic_action_path.h`: for each mapped action, the window it actually plays
(from `src/meshy_clips.h`), its contact fraction (from
`assets/models/meshy_clips.json`), and nine samples of planar offset in metres,
expressed relative to the root position at the contact frame and indexed by
action progress `u`. Nine actions are covered.

`drawCharacter()` adds that offset to the drawn position, rotated by the
player's yaw and eased with a smoothstep over the first and last 15% of the
window so nothing pops at either end of the action. `carriedBall()` is a wrapper
that applies the same offset, so a carried ball cannot detach from the hands
while the body walks.

It is presentation only. Possession, ball flight, contact detection and the
rules engine keep reading the simulation position; no distance, deadline or
outcome changes. `GF_NO_ACTION_PATH=1` disables it for A/B captures and the
startup line prints `ACTION_PATH presentation_root_path=on|off`, so any capture
says which mode produced it. Measured on the kick review: the drawn body sits
0.339 m from the simulation position instead of 0.309 m, and the ball is 0.158 m
from the boot at release instead of 0.189 m (limit 0.20 m). The legacy take is
unchanged - both because it is not an owned record and so gets no path, and
because that is the check that the offset is not leaking into takes it should
not touch.

Offsets at the start of each window, relative to the root at contact, largest
first: kickout -1.82 m, penalty -1.01 m, free from hand -0.93 m, fall -0.90 m
lateral, kick -0.24 m, catch -0.005 m. A catch happens where the player stands,
which is why its path is flat.

The simulation still does not travel the authored path. The drawn body walks
over a support foot that the simulation does not move with it, so the plant foot
slides against the ground by the same offset the body moves. Consuming the path
in the simulation - with foot-plant IK holding the support foot, and the
resulting change to action timing - is a separate decision, not made here (#692).

The header is generated, so `python3 tools/gen_action_root_path.py --check` runs
in `make test` and fails if the table drifts from the records;
`tests/action_path_tests.py` pins the table's own properties. It is deliberately
not listed in `shared/arena_motion/runtime_inventory.json`: that inventory pins
the shipped assets under `assets/models` and `aussies_rules_3d/public/assets`,
and a regenerated source header is not one of them.

### Per-action A/B captures

The kick had a scripted capture; the other action groups did not. `--action-review <group>`
records one clip per group with real input, and every resolved segment prints the same line:

```
ACTION_REVIEW release group=kick action=free_kick frame=91 action_t=0.500 clip=33 clip_t=1.407 limb=foot contact_m=0.0525 target=0.200 ceiling=0.200 result=ok video_t=3.0000 fps=30
```

`contact_m` is the numeric check: the distance from the ball the renderer draws to the limb that
should be striking it - the kicking foot (ankle-to-toe segment, so a ball on the deck is not scored
from the ankle joint), or the hands. It is measured on the frame before the sim releases, because
poses are built at draw time, and it is the same measurement the kick review's 0.20 m gate uses.
Resolved actions with no release tick use the same measurement taken at their closest approach and
report it on a `contact` line instead of a `release` line.

| group | segments | what is pressed | script |
|---|---|---|---|
| `kick` | 4 | kick, free kick, kickout, ground kick (restart taken by the acting player) | `shotScriptActionReview` |
| `catch` | 1 | a ball dropped onto the player from 3 m | same |
| `pickup` | 2 | a loose ball run onto, then a bounce | same |

`gaelic-motion-visual.yml` runs one job per group (`Action group capture`), records
`build/action-review/<group>.mp4`, fails on `MOTION FAIL` (a segment that never resolves), and
gates on `contact_m <= 0.20`. Each release/contact gets its own preview, cut around that segment's
`video_t` with `tools/review_video_payload.py --kick-detail --release-time`, so the four kick-group
releases each show the ball leaving the boot rather than one fixed second of the clip.

**Rendered capture, CI.** All three groups resolve and gate green (run 48268516533, commit
`6a92555e`). These are the numbers the renderer draws, not the proxy:

```
ACTION_REVIEW release group=kick action=kick        frame=27  clip=32 clip_t=1.277 limb=foot  contact_m=0.0741 result=ok
ACTION_REVIEW release group=kick action=free_kick   frame=91  clip=33 clip_t=1.407 limb=foot  contact_m=0.0525 result=ok
ACTION_REVIEW release group=kick action=kickout     frame=155 clip=34 clip_t=1.218 limb=foot  contact_m=0.2018 result=above_target (ceiling 0.250)
ACTION_REVIEW release group=kick action=ground_kick frame=211 clip=35 clip_t=1.479 limb=foot  contact_m=0.1601 result=ok
ACTION_REVIEW contact group=catch  action=catch     frame=35  clip=39 clip_t=0.880 limb=hand    contact_m=0.1322 result=ok
ACTION_REVIEW contact group=pickup action=pickup    frame=37  clip=36 clip_t=1.307 limb=nearest contact_m=0.1596 result=ok
ACTION_REVIEW contact group=pickup action=bounce    frame=105 clip=38 clip_t=0.630 limb=hand    contact_m=0.0000 result=ok
```

Three things that only showed up once the captures were real input:

- **A trigger-resolved action has no release tick.** A catch, a pickup and a bounce end when the
  rules resolve them, not when the clip reaches a contact frame, so the gap is the *closest* the
  drawn limb gets to the drawn ball while the action is drawn, reported on the frame it ends.
  Sampling at the resolution frame instead read 0.28-1.36 m, because by then the limb is already
  pulling away.
- **The limb is not the same for every action.** A catch and a bounce are hand actions; a pickup is
  whichever of the two feet or two hands ends up nearest, so its line says `limb=nearest`. Measuring
  every pickup against the kicking boot read 0.84 m.
- **The bounce reads 0.0000 m by construction.** The ball starts in the drawn hand and leaves it, so
  the closest approach is not evidence of a strike - for that action the gate is the resolution
  itself (the segment resolves and the clip is drawn), not the distance.

The capture also has to run from a live match, and `newMatch()` ends in `game_start_half()`, which
places a restart and leaves `pickup_delay` set. That timer only ticks down while the ball is loose,
and the review hands player 9 the ball on frame 1, so it stayed at 0.4 s for the whole recording -
and both the high catch and the foot pickup refuse to resolve while it is above zero. The review
now clears it at setup. The pickup group had only ever passed because it cleared the timer itself,
which is what hid this: the catch recorded a segment with no contacts and no release, and the
headless fixture in `validate_action_review_fixtures()` drops the same reset to prove it.

**The same gate, headless.** `motion_headless` runs every releasing action through the rules and
poses the clip the frontend would draw, frame by frame, reporting the closest the drawn limb gets
to the drawn ball (`min_gap_m`) and the value on the last frame before the release
(`release_gap_m`). It is a bone proxy - the raw clip pose, no torso shaping or contact IK - so it
is compared against the same 0.20 m target but is not the rendered number:

```
release_contact action=handpass limb=hand frame=6 min_gap_m=0.1721 release_gap_m=0.1754 target=0.200 ceiling=0.200 result=ok
release_contact action=kick limb=foot frame=11 min_gap_m=0.1000 release_gap_m=0.1000 target=0.200 ceiling=0.200 result=ok
release_contact action=free_kick limb=foot frame=15 min_gap_m=0.1000 release_gap_m=0.1000 target=0.200 ceiling=0.200 result=ok
release_contact action=kickout limb=foot frame=19 min_gap_m=0.2026 release_gap_m=0.2026 target=0.200 ceiling=0.250 result=above_target
release_contact action=ground_kick limb=foot frame=15 min_gap_m=0.2437 release_gap_m=0.2437 target=0.200 ceiling=0.250 result=above_target
```

**Open item, not silently absorbed.** The drop-punt kick, the free kick and the handpass meet the
0.20 m target in the proxy. The two *placed-ball* kicks do not: 0.2026 m and 0.2437 m. The cause is
where the drawn ball lives, not the animation - for a placed kick `carriedBall()` puts the ball where
the contact bone sat at contact, and that bone is an ankle standing about 0.15 m above a ball resting
on the deck, plus 0.08 m forward. The clips' closest approach is therefore limited by the placement,
not by the swing.

They are held at their measured value (`ceiling=0.250`, `result=above_target`) rather than waved
through by widening the target, and moving the drawn ball for placed kicks is a visible presentation
change that needs the owner's call - the same shape of decision as the 1.8 m kickout slide in S3.
The rendered captures still gate at 0.20 m, so if the placement is fixed the proxy will follow and
the two rows should turn `ok`.

### Matcher cost

Two numbers, deliberately separate, so a motion regression cannot hide inside a
rendering one.

**Matcher-only, headless, no renderer.** `motion_headless` runs 30 players doing
one trajectory gait search and one guarded action entry each, 1200 iterations:

```
synthetic_search=30_gait_plus_30_guarded_action iterations=1200 ms_per_iteration=0.0280 median_ms=0.0275 p95_ms=0.0336 gait_hits=36000 action_selected=36000
```

That is about 1 microsecond per player per iteration: 0.03 ms of a 16.7 ms frame
at 60 Hz, and it is the worst case, because a real frame only searches an action
when one starts. Median and p95 are reported next to the mean so a scheduler
hiccup cannot pass as a regression.

Before/after this change, three runs each on the same workload (identical
sources, the only difference being whether the probe samples per iteration):

| build | `ms_per_iteration` |
|---|---|
| before (mean only) | 0.0281, 0.0282, 0.0286 |
| after (mean, per-iteration samples) | 0.0280, 0.0277, 0.0281 |

So the extra `clock()` pairs cost nothing measurable once the overhead of a
`clock()` pair is measured (200 empty pairs) and subtracted from each sample;
without that subtraction the mean drifted up by about 6%, which is why it is
there.

**30-player scene, `--bench`.** `--bench N` prints
`BENCH tier=… quality=… skin=… frame=… update=… skin=… world=… gpu+swap=… chars=… match=…`,
where `match=` is the time the 30 players spent inside `matchAction()` in one
frame, averaged over the measured frames (the off-screen skip happens after the
matcher, so every player is counted). With `GF_BENCH_EVIDENCE=1` each frame also
emits `BENCH_MATCH frame,match_ms`; `docs/architecture/baselines/gaelic_frontend.py`
folds it into `summary.json` as `ms.match.{median,p95}` and writes `match.csv`
next to `timing.csv`, so the frontend-baseline workflow records matcher cost
alongside frame time. Logs that predate `BENCH_MATCH` still extract; a partial
column is rejected.

First recorded CI run (`Gaelic frontend baseline`, run 48251887978, PR #798:
600 frames, 1280x720, software GL, CPU skin, quality 0, 30 players):

| case | `match` median | `match` p95 | `frame` median |
|---|---|---|---|
| render (drawn) | 0.0019 ms | 0.0029 ms | 178.4 ms |
| clock (`--bench-nodraw --bench-skip 3`) | 0.0 ms | 0.0 ms | 0.60 ms |

Two things to read from that. On a normal frame the matcher costs about 2
microseconds across all 30 players, roughly 0.01 % of a 60 Hz budget — a frame
only searches an action when one starts, which is why this is 15x cheaper than
the synthetic every-player search above. And the clock case, which skips the
draw, reports exactly 0, so the column really is scoped to the drawn scene and
cannot silently absorb simulation work.

### Support-foot hold (presentation only, `GF_NO_CONTACT_IK`)

That offset moves the whole drawn body while the pose itself is in-place, so the
foot carrying the player's weight travels with it: 0.24 m on the kick, 1.8 m on
the kickout. `src/contact_ik.c` computes the model-space target that leaves the
support foot where it was - the inverse of the offset, rotated into the body's
basis - and `holdSupportFoot()` applies it with the same two-bone solver the
planting code uses. Only the support leg is touched; the kicking leg keeps the
authored swing, and the hold fades out as the foot leaves plant height (1.0 at or
below 0.125 m, 0 at or above 0.185 m), so an airborne foot is never pinned to the
grass.

`GF_NO_CONTACT_IK=1` disables it. The startup line prints
`CONTACT_IK support_foot_hold=on|off`, and the kick review prints both the
instantaneous and worst-case numbers:

```
CONTACT_IK release support=right drift_before=0.240 drift_after=0.022 weight=1.00 enabled=1
CONTACT_IK summary samples=214 worst_before=0.240 worst_after=0.022 enabled=1
```

The numbers below come from the headless check, which needs no renderer:

```
contact_ik offset=0.00 yaw=0.62 drift_before=0.000 residual=0.000
contact_ik offset=0.24 yaw=0.00 drift_before=0.240 residual=0.022
contact_ik offset=0.24 yaw=0.62 drift_before=0.240 residual=0.017
contact_ik offset=0.20 yaw=-2.10 drift_before=0.202 residual=0.023
contact_ik offset=1.80 yaw=0.30 drift_before=1.800 residual=1.142
```

The 0.017-0.023 m left on a 0.24 m kick is the two-bone solver's own floor at a
near-straight standing leg - it clamps the chain 1 cm short of full extension -
not the action path. The 1.8 m kickout offset cannot be held at all: a leg
reaches roughly 0.66 m of it, so 1.14 m of slide stays, and the probe reports
that rather than pretending the slide is gone. Fixing the kickout needs the root
path itself, not IK.

`tests/contact_ik_tests.c` covers the target maths, the drift metric, the plant
weight and the toggle; `motion_headless` runs the same hold on a synthetic leg,
so `make test-motion-model` fails if it stops holding.

## Offline bake

The headless raylib 5.5 baker/checker can run on Linux with GCC, GNU ld and
Python 3, without an installed raylib or a display:

```sh
make -C Gaelic_Football_3d test-motion-model
# Or persist a cache from the game folder:
cd Gaelic_Football_3d
make motion_headless
./motion_headless assets/models/gaelic_player.glb assets/models/gaelic_player.gfmotion
```

It compiles only the vendored raylib 5.5 animation loader and uses the same
sampling, metadata detection, cache writer and model validation as the game.
It currently supports self-contained `.glb` models and raylib 5.5 cache files;
a raylib 6 game will reject the cache and use runtime sampling. The checker also
runs rules-input and search probes before returning success. The temporary
cache used by `test-motion-model` is automatically removed.

Alternatively, with the built game, raylib and a graphics environment:

```sh
./gaelic_football --bake-motion assets/models/gaelic_player.gfmotion
./gaelic_football --motion-cache assets/models/gaelic_player.gfmotion
```

On Windows use `gaelic_football.exe`. The game's baking option opens a window,
samples the GLB through raylib, writes the cache and exits. Use `--model PATH` with both commands for
another model. Without a cache, or if it is invalid, the game samples at startup.
`--no-motion-match` disables gait and action matching. A failed action bake or
search falls back to the original clip/time selection.

The little-endian container (v5, 48-byte header recording `AM_CACHE_VERSION`)
stores the five gait clips and pre-contact entries for every deadline-driven
action, including action/ball/limb tags and time to contact. The
model fingerprint, raylib version, schema, payload checksum, row counts and
finite values are checked. The game also validates the expected clip, sample
and action/contact layout against its loaded clips and detected metadata before
using the cache. Old v1 caches are rejected and rebuilt at startup; rebake them
with `--bake-motion`. The fingerprints detect accidental mismatches, not hostile
files. Bump the cache version whenever the IDs or extraction semantics change.
Caches are local build artifacts; no new animation assets are added.

### Which actions use the entry search

Six actions have authored metadata and are served by the same entry search:
handpass, solo, kick, free kick, kickout and ground kick (`motionActions[]` in
`src/main.c`). `motion_headless` prints one `action_coverage` line per action
(entry rows and whether metadata exists) and fails when any of the six lacks
either, so a silent fallback cannot pass `make test-motion-model`.

Each of the six is also driven through a real input at 60 Hz and 30 Hz in two
identical rules states, only one of which uses the matcher (`action=... saw=
matched= retimed= ...`). The gate is threefold: the action was observed, a plan
was selected, and the plan reaches the action's detected contact exactly at the
simulated deadline; the ball, possession counters and event must stay
bit-identical between the two states, which is what makes the search
presentation-only. `retimed` counts samples whose clip time differs from the
ordinary selector. Kicks retime the whole wind-up (every sample at 60 Hz);
handpass and solo normally select the authored entry, so `retimed=0` there means
"the authored phase already hits the deadline", not "the search fell back".

The release tick is checked separately from the run: with the matcher on and
off the release must fire on the same tick (`release_frame=` versus
`release_frame_off=`), and on that tick the drawn clip time (`release_clip`)
must already be the detected contact, within one simulated tick of overshoot.
Where the ordinary selector would be short of the contact pose, the matched
timeline has to close the gap or the check fails. At 60 Hz the ordinary selector
draws clip time 1.083 s on the kick's release tick while the detected contact is
1.297 s; the matched plan draws 1.304 s. Free kick 1.280 -> 1.430 s (contact
1.430), kickout 1.183 -> 1.247 s (contact 1.233), ground kick 1.450 -> 1.517 s
(contact 1.517). Handpass and solo already sit on the contact pose at release,
so their `release_clip` equals `ordinary_clip`. This is the headless counterpart
of the rendered `KICK_REVIEW release frame=` equality gate, so the same claim is
now checked without a GPU.

Catch, pickup, tackle, bounce and fall are trigger-resolved: their simulated
contact is 0 (`game_apply_canonical_action_timing`), so there is no wind-up to
stretch and the 0.5-1.8x authored-speed rule has nothing to synchronise. They
stay on the ordinary selector until the hand-to-ball alignment work provides a
pose-anchored entry; inventing a deadline for them would retime the rules, not
the presentation. The headless gate enforces this split in both directions: a
deadline action with no metadata fails, and a trigger-only action is not
required to have any.

## Kick timing investigation

The headless model test now queues a real kick through `game_update` for the
loaded Meshy and legacy mappings, at 30, 60 and 120 updates/s and four sub-tick
phases. It checks one release with finite flight data, no release after
pre-contact possession loss, and identical ball state with/without the observer.
The shared `am_action_step_events` diagnostic checks crossings without issuing
simulation events. A post-action interval catches duplicated release callbacks.

For the shipped model, the selected Meshy kick detects contact at 0.909 s of
0.938 s; the legacy kick detects 0.298 s of 0.937 s. In one of four sampled
30 Hz phases the Meshy action ended in the same update as release, so the next
pose selection no longer sees that action. This did not occur in the sampled
60/120 Hz or legacy cases. Discrete-step offsets, phase selection and the
current render/update ordering matter: this is not a rendered or comprehensive
real-time test. It confirms that clip selection changes gameplay timing and can
remove a post-release action pose. Do not equate the scripted forced-contact
capture with a live gameplay release. Contact detection remains a speed
heuristic and needs clip-level, ball/foot and rendered validation before any
timing or default-action changes.

The `GF_KICK_REVIEW=1` visual fixture drives a real kick input through the
normal simulation rather than scrubbing or marking the action released. It
captures the selected and `--no-meshy` actions at 30 simulation updates/s;
see workflow `gaelic-motion-visual.yml`, job `kick-review`. In run
[46296035761](https://github.com/pronane/c_games/actions/runs/46296035761),
both released once, at action time 0.933 s (Meshy) and 0.300 s (legacy).
At the callback, the previous rendered foot joint was 0.120 m / 0.280 m from
the previous drawn carried ball, and 0.429 m / 1.008 m from the simulation's
launch point (Meshy / legacy). These are one-frame-old joint-centre and launch
position proxies, not ball-surface collision, toe contact, or a frame-perfect
visual measurement. The live release does not apply the handpass-only visual
correction. Captures use a controlled stationary fixture, and do not settle
naturalness, other frame rates, or the proper replacement contact time.

### Experimental kick release handoff

`--kick-release-assist` is **off by default**. It leaves the simulation ball,
release clock and action timing untouched. If the same player has a recent
carried-ball draw and a fresh, fully blended selected kick pose, it tentatively
anchors the first flight draw to the prior drawn ball and fades back to the
simulation trajectory over 0.15 s. The first post-update simulation position,
not the callback launch position, is used to calculate a correction; anchors
more than 1.25 m from that position are rejected. Stale, absent, changed-player,
wrong-clip, blended, culled or interrupted situations fall back to normal flight.
The guard checks pose and ball sample age against 0.12 s of real time. The
entire correction is visual; a moving ball's visible path differs temporarily
from the simulated path and must be evaluated before this is enabled.

In the controlled 30 Hz [A/B run 46306971045](https://github.com/pronane/c_games/actions/runs/46306971045),
Meshy used the assist: its first rendered flight point was 0.000 m from the
prior carried-ball draw and 1.031 m from the post-update simulated ball. Legacy
was rejected by the 1.25 m distance guard (1.862 m gap), so its flight stayed
uncorrected. Release frame and launch vectors matched A/B for each mode. This
is one stationary scripted input and a 24 fps compressed preview, not proof of
foot contact, natural-looking travel, live match safety or other frame rates.
The unusually late Meshy contact and same-update action-end risk are unchanged.

## Release safety and visual alignment

`game.c` remains authoritative for action timing, possession and ball flight.
Its release notification is read-only. For a handpass, when a recent rendered
hand pose exists near the launch, the renderer applies a short bounded visual
correction from the hand toward the simulated flight position. This correction
never writes back to the ball state and clears on a new release or possession.
A missing/stale pose or an excessive offset skips the correction. Solo's visible
ball is at the detected toe at its visual contact time. Cross-fades, foot IK and
frame timing can still cause visible discrepancies: these need graphics testing.

## Validation and remaining work

### Clip metadata inventory

Run `python3 tools/motion_coverage.py` from this game directory to print a JSON
inventory of every animation name in the shipped GLB, any name-matched shared
Gaelic manifest records and their trajectory sample counts and contact values,
and the independently recorded Meshy contact value. It also lists shared
manifest IDs and Meshy names without a matching GLB name. The mapping uses the same Meshy name
conversion as the trajectory generator; it does not guess aliases for other
clips. Missing contact metadata is not automatically a defect: not every clip
has a ball event. A reported value is not evidence that contact is correctly
labelled, consumed at runtime, or visually aligned; differing sources remain
visible rather than being silently reconciled. The inventory does not measure
root motion or establish that a trajectory is correct.

For the current checked-in assets, 28 of 97 GLB names match a shared manifest
record; 69 do not, and 8 manifest IDs have no matching GLB name under this
mapping. These counts describe the mapping, not full runtime coverage. Re-run
the tool after asset or manifest changes rather than treating them as a gate.
Human review, full action and clip coverage, and target-device timing remain
open under #692 and #778. [The contact metadata audit](CONTACT_METADATA_AUDIT.md)
traces the differing pack, Meshy heuristic and runtime contact clocks.

- `make test` covers the rules, release interruptions, cache round trips and
  corruption, action tags, feasible entry selection, deadline alignment,
  presentation-only correction, gait adapter, portable core, and the
  documentation contracts for the action path, the review captures, the matcher
  cost, the contact IK and this production-path section (27 tests).
- `make test-motion-model` bakes and reloads the shipped GLB headlessly, checks
  old-cache fallback, drives all six matched actions through real rules inputs at
  30 and 60 Hz in two states that differ only in whether the matcher is on, and
  requires identical ball, possession, carry steps and events. It also covers
  one release / interruption, a culled handpass, first observation after
  release, the release-contact gate for the five releasing actions, the action
  review fixtures (catch, pickup, bounce), and the 30-player search benchmark.
  Unblended XZ foot position across 16 carry phases: before the guard, solo mean
  error 0.4012 m original versus 0.4558 m matched; after it 0.3937 m with no
  worse sample by this proxy. The synthetic 30-gait-plus-30-action search probe
  measures search only, not full game FPS. CI runs both test commands.
- `gaelic-motion-visual.yml` is the rendered half and runs on every PR: one
  capture per action group with the 0.20 m contact gate, the kick review, the
  real-input carry and handpass review, the contact / shoulder-barge / PBR /
  replay review, the Hurling capture, and the moving-kick captures at 30/60/120
  Hz, each with release-anchored previews. Run
  [48269910899](https://github.com/pronane/c_games/actions/runs/48269910899) is
  green across all 14 jobs at `b480e75d`.
- The two placed-ball kicks now meet the 0.20 m target in the drawn game (0.166 m
  kickout, 0.163 m ground kick): `meetPlacedBall()` brings the striking boot down to
  a ball on the deck, which also lies still from the whistle until it is struck. The
  headless proxy reads the bare clip and still reports 0.2026 m and 0.2437 m.
- Still open by choice: catch / pickup / bounce remain on the ordinary selector until
  their hand-to-ball alignment can anchor an entry.
- Add authored/captured trajectory data and more licensed Gaelic actions before
  extending the matcher beyond these clips. The shipped GLB has no moving bounce
  clip; Mixamo metadata in the source bounce FBX is not evidence of a licence.

### Player presentation follow-up

A supplied 37-second matching-on motion recording showed ball/hand overlap,
forward-leaning poses and close-ups that can crop the character. The recording
is a scripted scrub, not a normal match. The sampled source jog, run and carry
clips had forward-bending knees, while the stride and foot-plant IK could bend
some knees backwards. Leg IK now retains the authored pole where possible and
uses a model-forward fallback when a new target would reverse it; the two-bone
solver also clamps both too-near and too-far targets. A small, bounded upper
body correction reduces excessive forward lean in locomotion without changing
rules positions. The carried ball now uses the same centre as the full-weight
procedural grip, and the wrist targets are outside the ball.

`test-motion-model` exercises the shipped locomotion clips through the leg IK,
checking finite positions, knee direction and segment lengths, and checks torso
and grip bone-position proxies. These are numerical checks only: they do not
prove that the skinned hand mesh clears the ball or that motion looks natural.
The corrected rendering, foot-plant smoothness and real gameplay actions still
need visual A/B review. Trajectory matching, expanded actions, full 30-player
hardware profiling and the broader graphics work remain outstanding.

A follow-up visual review found the leg still looked too straight. A model-space
probe showed the old stride/plant adjustments brought the hip-to-foot reach
above 94% of the two-bone length in 28 of 41 run samples for each leg (versus
7 of 41 in the source run clip). The procedural stride and maximum reach are
now capped more conservatively; the model test checks the cap for both legs.
This may trade some foot locking for sliding and needs rendered evaluation,
especially at sprint speed. The motion matcher selects clip entries; these leg
IK adjustments are separate from the shared matching library.

A later recording showed a stiff jog, finger/ball intersection and apparent
shorts deformation. The jog now limits procedural stride expansion at lower
speeds, and fades a planted-foot constraint in and out using the shared
`am_smooth` helper. Finger bone *segments*, not just endpoints, are kept outside
an expanded ball in a full-weight procedural grip. The tests cover the fade at
30/60 Hz and segment distances for the shipped model. Neither bone clearance nor
these numerical tests establish skin/ball clearance or natural movement; this
needs fresh rendered A/B review. The shorts are separate skinned meshes. An extra pelvis-only offset has been
removed because it distorted the hip-to-leg hierarchy, but the mesh still
needs deformation/weight inspection; no cloth or mesh fix is claimed here.
Research sources and their code/data licence boundaries are in
`../shared/arena_motion/RESEARCH.md`; no third-party footage or motion data is
shipped or used to train a model.

The visual workflow also has a CMU experiment: it downloads a pinned BVH take,
checks its hash, imports and retargets it with Sprite Forge, and compares the
shipped jog against a temporary in-place candidate under identical quick motion
scripts. This tests real captured locomotion rather than only adjusting a
procedural clip. No candidate is installed or added to the repository; it must
be visually reviewed and is not proof of Gaelic skill or hand-contact quality.
See `../shared/arena_motion/RESEARCH.md` for source terms and limitations.

### Forward-jog direction

The shared gait helper compares low-foot movement over a cycle. For the
forward-jog slot only, clearly forward-moving low feet trigger reverse clip
playback; ambiguous and already-correct cycles retain their authored direction.
This is a heuristic, not a replacement for validated motion capture. Playback,
matching features and their velocities use the same mapping; cache container version 5
invalidates older extracted features. The shipped model triggers reversal.
Headless checks establish pose/feature alignment, not visual realism or shorts
mesh deformation. In particular, the shorts' skinned geometry and weights still
need rendered investigation; bone-length checks cannot validate their hem.

Locomotion cross-fades advance the outgoing cycle instead of holding the last
pose, using the same speed-dependent cadence as clip selection. This applies
only between locomotion clips; action and bounce timing remain unchanged. The
headless report includes low-foot velocity and pelvis-relative hand ranges for
candidate comparisons. These are raw clip-pose measurements, not a measurement
of final skinned vertices, ball carrying, ground slip or rendered appearance.

At lower forward-jog speeds (up to 2.2 m/s) the stride adjustment preserves the
captured leg pose; its additional reach ramps in through 3.2 m/s using the
shared cubic easing function. Foot planting remains enabled. This is a
presentation-only heuristic and does not change the player's world motion.
The headless model check also reports low-foot horizontal world-ankle motion
before stride adjustment, after stride adjustment, and after planting, at 30
and 60 Hz. It uses a constant straight-line speed, samples an ankle rather than
a sole vertex, and classifies low feet using the unadjusted clip; it does not
measure rendered slipping, skinned shorts, or general gameplay.

### Jog visual and shorts diagnostics

The manual visual workflow records both the shipped and local experimental CMU
model with their normal tracking camera and, separately, a world-fixed side
camera during frames 120–209 of the same scripted jog. The fixed view makes
field travel easier to judge; it does not automatically quantify foot slip.
The workflow saves the camera logs alongside the videos.

`python3 tools/inspect_shorts_skin.py assets/models/gaelic_player.glb` reports
bind-space low-hem vertices and their mean skin weights by side, for each
shorts mesh. In the current shipped model the two low hems have essentially
matching bind heights and approximately 97% corresponding-thigh / 3% pelvis
weights. This is an approximate bind-space band, not an animated hem or visual
proof; it does not identify the cause of the observed changing shorts length.

`python3 tools/inspect_shorts_motion.py assets/models/gaelic_player.glb`
evaluates the actual GLB jog transforms and linear-blend skinning on the
bind-selected hem vertices. It reports mean and maximum individual-vertex
thigh-local vertical offset ranges, not screen-space or cloth length. For the
first shipped shorts mesh sampled at 60 phases, the mean hem offset ranges are
about 1.4 mm and 0.8 mm; individual vertices reach 7.3 mm and 4.8 mm. The
experimental CMU candidate measured about 2.3 mm mean and 9.9 mm maximum
individual range on each side. These measurements exclude procedural IK,
renderer behavior, camera perspective and occlusion. They do not rule out the
reported visual issue or validate a fix.

`python3 tools/inspect_shorts_runtime.py MODEL.glb --tool ./motion_headless
--speed 3.5 --fps 60` extends this comparison: raylib 5.5 samples paired
poses before and after the same `lengthenStride` and `plantFeet` routines used
by the game, then the inspector skins the selected hem vertices. It checks
that GLB inverse binds agree with raylib's node-based bind convention. It
compares each vertex's thigh-local Y at the *same time* before and after IK;
this is not a measurement of the hem in world space or on screen. It warms up
for one second and samples three seconds at constant speed on a straight path.
The script excludes full rendering, turns, culling, transitions, other actions,
and any differences in raylib 6. The no-IK control and 30/60 Hz sampling are
tested. In the local experimental CMU jog at 60 Hz, across all nine shorts
meshes, the maximum paired IK change was 1.2 mm at 2 m/s and 2.4 mm at
3.5 m/s for a sampled vertex; mean-hem changes peaked at 0.34 mm and 0.69 mm
respectively. This is limited evidence for those scenarios, not a fix or proof
that the visually reported shorts issue is absent.

The runtime shorts inspector also supports `--scenario turn-transition`.
It synthesizes a straight jog followed by a turn, sprint, jog and stop; it
uses the same gait matcher, raylib 5.5 cross-fade sampling and leg IK as the
frontend. The position, speed and facing inputs are scripted rather than a
rules-engine match. Its report counts each chosen clip, actual cross-fade and
turn frames, and thigh-local per-vertex frame-to-frame movement. Turn frames
are categorized before cross-fade frames when both occur. These steps are not
on-screen hem movement or evidence of a visible pop. At 60 Hz, the local CMU
candidate sampled sidestep, jog, run and idle, with 60 turning frames and 79
cross-fade frames. Across nine shorts meshes the largest single-vertex
thigh-local step was 1.4 mm during turns, 3.7 mm during non-turn cross-fades,
and 6.4 mm during non-turn, non-cross-fade frames; the largest paired leg-IK
change was 4.1 mm. This does not cover actual gameplay, camera perspective,
raylib 6 or occlusion and does not establish the cause of the reported issue.

### Experimental jog arm assist

`--jog-arm-assist` is an **opt-in experiment**, not the default. A shared
helper profiles each hand's forward movement relative to its shoulder and the
opposite knee's forward movement relative to its hip. It enables a bounded
additional shoulder swing only where the source arm motion is small but
already correlates with the opposite leg. Strong, ambiguous and uncorrelated
source motion is left unchanged. The adjustment is phased by the current
opposite leg, fades through locomotion cross-fades, and rigidly rotates each arm
subtree so bone lengths are preserved. It is excluded during ball possession,
jumps and actions, and does not affect simulation or gait selection.

With the local experimental CMU clip, unblended wrist forward ranges relative
to the shoulder change from roughly 0.137/0.110 m to 0.191/0.160 m in the
headless bone proxy; the shipped jog's stronger arm motion is unchanged. This
is not a visual quality, hand-mesh, transition or performance guarantee. The
manual visual workflow records a separate `cmu-jog-arm-assist.mp4` beside the
unmodified CMU version for review. Do not make it the default based on these
numbers alone.

### Experimental relaxed jog fingers

The CMU BVH does not capture fingers. In the locally retargeted candidate,
its hand and finger joint rotations remain almost static and near the target
bind pose; this is not captured hand motion. The candidate's unblended wrist
centres average approximately 0.108/0.113 m forward of their corresponding
shoulders (bone proxy, not a rendered posture measurement). Increasing swing
alone does not change that mean arm posture reliably.

`--jog-hand-relax` is a separate **opt-in** experiment. For nearly static
finger joints only, it blends their local rotations toward the game's existing
idle pose, with a maximum correction of 0.25 radians per joint. It rebuilds
finger descendants parent-first so segments remain connected. Strongly moving
source joints retain their local animation, and both experiments are excluded
from carrying, jumps and actions. The target is a heuristic reference, not
captured CMU finger data or a claim of anatomically correct hands. Headless
checks cover local-angle bounds, bone lengths, unrelated bones, transitions,
and disabled/carry/action/jump guards; they do not check rendered hand mesh,
self-intersection, perspective or visual quality. The visual workflow records
`cmu-hands-before.mp4` and `cmu-hands-relaxed.mp4` with a closer tracking view
from frames 120–209, with arm assist enabled in both. Keep both experiments
off by default until reviewed.

### API-accessible review stills

The manual visual workflow also publishes two machine-readable GitHub check
runs with six downscaled stills per hand comparison video. They are bounded to
60,000 characters per check output and are not committed to the repository.
To retrieve them where the GitHub API is reachable but the artifact CDN is
not, run `python3 tools/download_review_frames.py RUN_ID --out build/review`
from the game directory (with authenticated `gh`). Full videos remain workflow
artifacts; still frames cannot establish fluid motion, timing, or foot slide.
This check publishing requires `checks: write` in the manual `jog-ab` job.

### API-accessible motion previews

The same workflow publishes bounded, three-second, 12 fps compressed MP4
previews for the two hand close-ups and two fixed-camera jog recordings. Run
`python3 tools/download_review_videos.py RUN_ID --out build/review` from the
game directory with authenticated `gh`. Each preview fits within one check
output, has a SHA-256 integrity check, and may be downscaled further to fit.
The hand view is cropped around the upper body; the fixed view is uncropped.
These are useful for inspecting timing, but their reduced resolution and frame
rate cannot replace the original 30 fps artifact or prove foot contact, mesh
intersection, or gameplay quality.

### Fixed-world detail and shared drift diagnostic

The visual workflow also records `original-feet.mp4` and `cmu-jog-feet.mp4`
with the same scripted motion and a closer stationary world-space camera during
frames 120–209. A shorter 15 fps preview is published through GitHub checks;
the player may leave this narrow view, and a compressed preview cannot resolve
all sole or fabric details. The original 30 fps recordings remain artifacts.

The shared `am_contact_drift_sample` utility accumulates horizontal world-space
path distance only across consecutive contact-proxy samples. The headless gait
report now uses it on each adjusted ankle with the existing low raw-ankle height
proxy; it reports a 2D mean speed in addition to the historical 1D forward
metric. It does not establish actual sole contact, rendered mesh clearance, or
correctness in a turning gameplay scenario. No simulation state depends on it.

### Sole detail and hand reference investigation

The visual workflow records matched `original-soles.mp4` and
`cmu-jog-soles.mp4` with a tighter **stationary** world-space view. The API
preview covers only 0.8 seconds at 20 fps and may be further downscaled; it is
not a substitute for the full 30 fps video. The scripted sole view hides selection markers to avoid covering the ground;
camera perspective and compression can still obscure true sole contact.

`tools/inspect_hand_references.py MODEL.glb` compares index-through-pinky bone
geometry across selected non-possession clips. Its spread and middle-joint bend
are direction proxies, not anatomical measures; it excludes the thumb, the end
of each finger and the skinned mesh. The workflow saves reports for both models
and publishes headless candidate before/after and idle-reference measurements
through a check. The headless report calls the reusable `am_direction_angle`
primitive from `shared/arena_motion`. None of these metrics select a reference or
change poses. No alternative is enabled without rendered review and joint/mesh
validation; the previous idle-reference experiment remains opt-in.

The shipped-model scan found that idle at 0.2 s has different left/right
middle-joint bend proxies (about 22 vs 5 degrees), while run and sidestep tend
to be substantially more curled. Keeper poses are purpose-specific; none is
established as a better relaxed running reference. The CMU candidate's
headless test reported index-to-pinky direction spread of 28.9 degrees on both
sides before the existing experimental correction and 13.1/21.5 afterward,
but captured images still look splayed. These are joint proxies, not fingertip
mesh spread or evidence of an anatomically correct pose. The asymmetry and
rendered uncertainty argue against automatically promoting another clip.

### Experimental fingertip mesh probes

`tools/inspect_hand_mesh.py MODEL --tool ./motion_headless --mode N` compares
paired raylib 5.5 jog poses using CPU linear skinning of the model's `v0_body`.
It selects the distal 20% of vertices strongly weighted to each index, middle,
ring and pinky tip bone, and reports adjacent fingertip-cap centroid gaps,
minimum *sampled vertex* distances and maximum paired displacement. It excludes
the thumb, most finger surfaces, triangles and self-occlusion. The result is
not collision detection, anatomical validation or a substitute for a render.
The basic point and skinning operations live in `shared/arena_motion` for reuse.

Mode 0 is an unmodified control; 1 is the existing opt-in 0.25-radian idle
reference; 2 is an additional opt-in **experiment**, `--jog-hand-relax-strong`,
which permits at most 0.5 radians per eligible joint using the same shared
bounded rotation helper. Neither is enabled by default. Both retain the
possession/action/jump and transition guards. The stronger correction is not a
new reference or a validated natural pose, and should not be promoted based on
point gaps alone. The workflow produces three matched hand videos, sampled
stills and mesh proxy reports for comparison.

In workflow run 45854098631, the CMU candidate's mean adjacent fingertip-cap
centroid gaps (left/right) were 43.1/43.1 mm unmodified, 36.2/41.8 mm with
mode 1, and 33.5/45.4 mm with mode 2. The stronger setting moved some sampled
tip vertices by up to 44.5 mm and increased the right-hand gap. The six
close-up stills still showed splayed fingers, with no persuasive overall visual
improvement. These are sampled cap metrics, not triangle collisions, and the
three captures are not proof of frame-perfect comparison. Do not promote the
stronger setting on this evidence; a more suitable, validated hand reference
and mesh-level intersection checks remain open.

### Mirrored-reference experiment

`--jog-hand-relax-mirrored` is a separate opt-in experiment, capped at 0.25
radians per joint. It uses the existing idle left-hand local finger reference
on the left and an X-reflected copy on the right, using the shared quaternion
reflection helper. The adapter checks matching bone and parent names, very low
jog finger motion and approximate mirrored source local rotations; if a right
joint fails these checks it receives no local correction. These heuristics do
not prove mirrored rig bases, anatomy, triangle clearance or visual quality.
Mode 3 in the fingertip mesh tool evaluates this experiment. Carry, jump,
action and locomotion transition guards are the same as the other prototypes.
All remain off by default; no motion capture finger data is being claimed.

Run 45855729295 found all 15 candidate right-hand joints eligible for this
mirrored experiment. Mean adjacent fingertip-cap gaps were 43.1/43.1 mm before,
36.2/41.8 mm with the original idle reference and 36.2/36.2 mm with the
mirrored reference (left/right). This shows improved *proxy symmetry*, not proof
of natural hand shape or a reduction in intersections; the sampled close-ups
still show open, splayed fingers. Maximum sampled tip displacement in the
mirrored case was 18.3 mm. Keep it experimental pending better reference and
surface/visual evaluation.

### Authored curl and sampled finger-surface check

`--jog-hand-relax-curled` is an opt-in, authored procedural reference (mode 4),
not external motion capture or a claim of a natural pose. Starting from the
mirrored idle reference, it composes local-X offsets on the four named finger
chains (not the thumb), for joints with the existing stillness and mirrored
source guards. Per-joint deviation from the jog is capped at 0.35 radians. The
local-X axis and offset choices are rig-specific, not general anatomy; moving
source joints are preserved, and possession/action/jump/transition guards are
unchanged. Shared `am_rotation_compose_local` supplies only the generic math.

`inspect_hand_mesh.py --surface` also skins selected proximal/distal finger
triangles from `v0_body` and tests pairwise overlap across five fingers at 12
sampled clip phases, using the shared floating-point triangle-overlap helper.
It intentionally excludes weakly finger-weighted and palm triangles, so it can
miss intersections, containment, self-overlap within a finger or collisions
between phases. Contact/touch within numerical tolerance counts as overlap.
This is a screen for selected surfaces, not proof that the mesh is collision
free or that a pose is anatomically correct. Neither correction is default.

In run 45857933327, the candidate's mean fingertip-cap centroid gaps were
43.1/43.1 mm before, 36.2/36.2 mm with the mirrored idle reference and
30.9/30.9 mm with the authored curl (left/right). Max sampled tip displacement
was 33.4 mm. The selected-triangle screen found zero pair overlaps in 12
sampled phases for both the raw CMU pose and the curled pose; this does not
cover the excluded surfaces, between-frame motion or containment. Retrieved
close-up stills show noticeably more curled, less open fingers than before,
but this is not an anatomical or motion-quality verdict. Keep the experiment
off by default until it is reviewed in full-resolution motion and broader
scenarios.

### Curled-hand transition and guard investigation

`tests/hand_transition_tests.py` drives the raylib 5.5 presentation blend and
hand correction through scripted idle, jog, run, carry, jump, handpass and solo
states at 30/60 Hz. Guarded states must be exact no-ops. It reports the largest
per-frame change in the *local correction quaternion*, including state
boundaries; this isolates the added hand correction, not the rendered pose or
actual gameplay. At 30 Hz on the shipped model the hard guard switch removed up
to about 20 degrees of correction in one frame when carrying, jumping or
starting an action; an unguarded jog previously also resumed without a fade.
Guard onset stays immediate because delaying it could interfere with ball or
action posing. The subsequent re-entry ramp is documented below. The curled
experiment is not ready to default on.

With `--surface`, the script also checks selected skinned finger triangles at
one mid-state sample for each scripted state; guarded samples must match the
uncorrected geometry. This is not complete mesh, live gameplay, continuous
collision or visual validation. The workflow publishes 1.2-second 24 fps
closer hand crops through the API; original 30 fps videos remain artifacts.

In candidate run 45860524131, the synthetic guard switches produced an
approximately 20.08 degree one-frame local-correction removal at both 30 and
60 Hz, despite exact no-op behavior during carry, jump, handpass and solo.
The selected-triangle mid-state scan also reported overlapping triangle pairs
in the unmodified run, carry and solo clip poses; adjusted and raw counts were
identical at those samples. These are partial headless clip/blend poses without
ball IK or a live match, so they are a warning to investigate, not a diagnosis
of the complete rendered hand. The detail previews were retrieved at 480 pixels
wide and 24 fps; sampled images show a less-open curled pose, but neither the
full-resolution video nor transition motion was visually verified here.

### Guarded re-entry ramp

The opt-in curled mode uses the shared `am_guarded_fade` helper to reintroduce
its correction over 0.20 seconds after an exclusion ends. Guard activation
still resets the envelope immediately to zero, so possession, action and jump
poses remain exact no-ops. The envelope also resets on match/training start and
when a player is hidden or culled, preventing stale re-entry after missed
frames. The ramp multiplies the existing locomotion blend; modes 1–3 and
simulation state are unchanged. A 30/60 Hz scripted regression checks the
previously abrupt jump-to-jog correction re-entry. Abrupt **guard onset** still
exists by design and needs an action-aware solution and rendered validation.

Candidate run 45862807573 reduced the scripted jump-to-jog first-frame
correction change from 20.08 degrees to 1.49 degrees at 30 Hz and 0.40 degrees
at 60 Hz. Carry, jump, handpass and solo still remained exact no-ops, while
entry into those guards continued to remove up to 20.08 degrees in one frame.
These are local-quaternion correction deltas in a synthetic presentation
scenario, not proof of visually smooth real gameplay or full mesh clearance.

### Scripted cradled-hand surface screen

`tools/inspect_hand_grip.py MODEL --tool ./motion_headless` generates and
verifies actual bind rotations from the GLB, runs 12 hand-picked standing,
carrying, solo, handpass, catch and pickup clip states through the frontend's
`balanceTorso` and `cradleBall` functions, and skins selected finger surfaces.
Its paired curled/disabled outputs must be exactly equal while possession or
action guards apply. The workflow also checks the generated bind rotations
against raylib 5.5's actual renderer-loaded bind pose.

The surface report covers selected triangles only. Where normal non-action
carrying gives a valid cradle centre, it also screens the selected triangles
against a radius-0.11 m sphere using a shared point-to-triangle distance helper.
It deliberately omits the sphere for action states: `carriedBall` uses a
different, time-dependent ball position there. This is a small synthetic set,
not real input, complete mesh intersection, live ball physics, animated
transitions or rendered validation; partial cradle blends can also obscure
whether an overlap comes from the clip or procedural adjustment.

A diagnostic-only `--clearance METRES` override allows a controlled offline
sweep; it does not change the game's grip settings. On the shipped model's
five sampled non-action cradle poses, the default 0.012 m clearance produced
29 selected ball-triangle overlaps in jog-b (left) and 9/6 in sprint-a/b
(right); 0.025 m reduced these to 0 and 3/3, and 0.040 m produced none in
these samples. Triangle counts are not penetration depth, and zero here does
not establish whole-hand clearance or a natural-looking grip. In particular,
changing the game default on this evidence alone could make the hands float.

The grip report also gives the minimum selected-triangle distance to the ball
surface (negative means the selected surface enters the sphere), and how many
selected triangles are within 10 mm. These counts are not area-weighted; the
minimum is not a maximum penetration-depth or whole-hand contact measure.
For the shipped-model samples, raising clearance from 12 to 25 mm removed the
jog-b overlap but put the closest selected triangles of both standing/jogging
hands 11.5–16.1 mm away, with none within 10 mm; sprint still overlapped.
At 40 mm the closest standing/jogging selected triangles were 25.3–30.3 mm
away, again with none within 10 mm. Sprint intentionally cradles with only the
right hand; the left hand is not expected to contact the ball. This tradeoff
argues against simply increasing the global clearance; more representative
surface coverage and rendered review are needed before modifying the grip.

#### Wider hand-influence screen

The ball report additionally selects each `v0_body` triangle if **any** vertex
has at least 25% combined influence from that hand or its finger joints. This
includes more palm, proximal finger and seam triangles than the distal screen,
but is still weight-selected rather than an anatomical segmentation. Forearm,
weakly weighted hand vertices, other meshes, triangle containment and frames
between samples are not fully covered. Gap is nearest triangle-to-centre
distance minus sphere radius, not penetration depth or contact area; triangle
counts are not area-weighted.

On the shipped GLB, this selects 3,263 triangles per side. At 12 mm clearance,
every standing/jogging sample has 78–112 selected triangles per hand within
the ball sphere. At 25 mm there are still 32–54; at 40 mm none in these samples,
with nearest selected surfaces 5.8–6.6 mm from the sphere. That refines the
finger-only finding: a large distal gap does not imply the whole selected hand
is equally far away. In the one-handed sprint samples, 566/578 right-hand
triangles intersect at 12 mm and 321/319 even at 40 mm; the nearest selected
surface to the sphere centre is approximately 14 mm and 41 mm respectively
for a 110 mm radius sphere. These are synthetic poses and a sphere proxy, not
rendered proof or reliable penetration depth. They do suggest the sprint grip
needs separate investigation rather than a global clearance increase.

The broader report further identifies the subset of triangles where at least
one vertex has 25% hand-bone influence, and records wrist-origin distance to
the sphere centre. Subsets overlap, so do not add their counts. On the shipped
GLB this subset contains 684 triangles per side. In the two sprint samples at
12 mm clearance, the right wrist origin is 124 mm from the centre of the
110 mm sphere, yet 526/549 palm-influenced triangles overlap it. At 40 mm,
the wrist is 152 mm out, but 321/319 palm-influenced triangles still overlap.
For comparison, standing/jogging show 72–91 palm-influenced overlaps at the
default and zero at 40 mm. The sprint target is behind and close to the ball
centre, and hand orientation places a substantial amount of palm-influenced
surface inside the sphere despite the wrist being outside. This is evidence to
investigate wrist placement and orientation together, not a proof of the best
correction: these weight-selected triangles may include seams, and rendered
and continuously animated gripping still need examination.

#### Offline sprint wrist offset experiment

`inspect_hand_grip.py --clearance 0.012 --sprint-offset X Y Z` applies a
bounded model-space offset in metres to the sprint wrist target *after* the
normal ball projection, before the existing arm IK and hand orientation. It
uses the same cradle implementation; the game always passes zero and gains no
new gameplay setting. It does not alter the scripted ball centre or finger
plant targets. Offsets can push the target past arm reach, where IK clamps it.

At the default clearance on the shipped GLB, a deliberately large offset of
(-0.08, 0, -0.08) m reduced the wider right-hand sphere-overlap counts from
566/578 to 68/66 in the two sprint samples; 4/6 selected distal triangles
still overlapped. The wrist moved from 124 mm to 233 mm from the centre. A
side-only (-0.08, 0, 0) m offset yielded 139/135 overlaps; a backward-only
(0, 0, -0.08) m offset yielded 302/299. This is only a coarse numerical
experiment, not a proposed setting: such large displacement could stretch the
palm/finger skin, distort the arm or float visibly. It leaves the ball and
finger targets unchanged and does not prove continuous, full-mesh or rendered
contact. A useful correction would need to address wrist, orientation and
finger shape coherently and be reviewed in motion.

The grip report also compares wrist-to-finger-root and arm joint-origin spans
with the GLB bind pose. These are geometry proxies, **not** skin strain or
proof of anatomical correctness. On the shipped model's sprint samples, the
default wrist-to-index-root span is 172 mm versus 117 mm in bind (1.47×), and
wrist-to-thumb-root is 153 mm versus 49.5 mm (3.09×). With the large
(-0.08, 0, -0.08) m experimental offset, they increase to 231 mm (1.98×) and
206 mm (4.15×) respectively. Upper-arm and forearm origin spans stay within
0.1% of bind in those samples. The wrist-only offset therefore makes an already
large wrist-to-root discrepancy worse, even as the sphere screen improves.
Because finger origins are deliberately planted independently of the wrist,
this proxy motivates a coherent wrist/finger adjustment and skin inspection;
it cannot alone establish the shape or amount of visible deformation.

`--finger-follow 0..1` adds another **headless-only** counterfactual to the
sprint offset experiment: after the regular cradle, it translates the right
finger-joint origins by that fraction of the actual solved wrist displacement.
It does not reorient the hand, rebuild finger targets, run collision response,
or change the game. Full follow preserves the original wrist-to-finger-root
spans, including their pre-existing discrepancy from bind.

With an (-80, 0, -80) mm offset, no follow gave 68/66 wider selected-surface
sphere overlaps in the two shipped sprint samples. Full follow maintained the
default wrist-to-index and wrist-to-thumb spans (1.47× and 3.09× bind) but gave
192/472 wider overlaps, all in the selected distal-finger triangles. Half
follow gave 429/446 wider overlaps. With a smaller (-40, 0, -40) mm offset,
full follow gave 583/596 wider overlaps, compared with 252/241 without follow.
Counts can increase as planted fingers move into the ball; they are not an
area or depth measure. These synthetic tests demonstrate the tradeoff, not a
viable hand pose: rigidly following the wrist does not re-wrap the fingers,
restore bind anatomy, or establish rendered/live motion. A coordinated grip
solver or authored poses should be evaluated before changing the default.

`--finger-replant` is a further headless-only probe, requiring a positive
`--finger-follow`. It applies the existing segment-based `plantFingerClear`
step to the translated right finger chains relative to the scripted ball, with
its existing limited radial scaling. This is not a full finger IK or true mesh
collision solver. For the large (-80, 0, -80) mm offset and full follow, it
reduced sampled wider right-hand overlaps from 192/472 to 48/96, while the
index wrist-to-root span rose from 1.47× to 1.56× bind (thumb remained 3.09×).
Selected finger self-overlap pairs increased from 211/258 to 260/286. The
smaller offset produced 198/174 wider ball overlaps; most were palm-influenced.
These are two synthetic phases with a sphere proxy and overlapping triangle
selections, not continuous contact or rendered evidence. Segment clearance
alone cannot solve the palm and finger tradeoffs, and none of these experimental
poses are used in gameplay.

### Scripted sprint-carry visual review

The manual visual workflow records a baseline sprint-carry close-up from the
carrier side with `GF_GRIP_REVIEW`; it verifies a full-weight, non-action
sprint cradle at frame 620 and publishes a bounded 1.2-second, 24 fps API
preview. This script forces possession and step state for the demo; it is not
unmodified live gameplay. The preview shows the carrying hand over the ball,
but compression, occlusion and angle limit inspection of palm/ball intersection
and deformation. It does not render the offline wrist/finger experiments.

The same scripted camera can render the rejected wrist/finger counterfactual
when `GF_GRIP_REVIEW` and `GF_GRIP_PROBE` are set together during a motion
recording. Only the scripted carrier during the sprint interval receives it;
ordinary gameplay and the baseline recording use the original cradle. The
probe keeps the large (-80, 0, -80) mm wrist offset, full finger follow and
segment replant used above. The workflow confirms matching frame-620
speed/holder/action/cradle values and records the probe's expected failure of
the existing 0.20 m nearer-wrist proximity check. That specific failure is
logged rather than aborting this experimental capture; baseline and all other
checks retain their normal behavior.

In workflow 45913473034, sampled frames from the compressed 480-pixel
24 fps preview show the probe's fingers looking more spread and displaced to
the side of the ball than the baseline. This supports rejecting the probe,
not enabling it. The camera still obscures some surfaces, and inspecting
sampled frames is not a full-motion or live-gameplay validation.

### Coherent sampled-hand prototype (offline only)

The shared engine now supplies a generic rigid child-pose rebase. The grip
inspector's `--coherent --clearance 0.012 --sprint-offset X Y Z` uses it to
carry the sampled clip's right-hand finger joints rigidly with the solved
wrist. This preserves their relative sampled positions and rotations rather
than independently planting each finger. It is an initial reference-pose
probe, **not** a coordinated wrapping solver: it does not curl the fingers or
apply surface contact, and it assumes rigid joint transforms without scale.
Nothing is enabled in the game.

On the shipped model, these two sampled sprint poses retain approximately 1×
bind wrist-to-index and wrist-to-thumb spans, and selected finger self-overlap
pairs fall from 211/258 in the default cradle to 56/49. But the unwrapped hand
penetrates the approximate ball severely: 3,140/3,166 of 3,263 selected
right-hand triangles intersect at zero offset. Even a large (-80, 0, -80) mm
offset leaves 570/582 overlaps and places the wrist approximately 233 mm from
the centre. The sampled clip's finger pose is not a gripping reference.
These selected, discrete CPU-skin measurements are not full-mesh, continuous,
rendered, or live gameplay validation. The next step requires a plausible
articulated grip reference or constrained finger solver; rigid placement alone
is not suitable to ship.

The offline coherent probe also accepts `--curl-strength 0..3`: it applies
this rig's existing authored local-X curl amounts (0.20/0.35/0.20 radians at
strength 1) to the four non-thumb finger chains, rebuilding child transforms
parent-first from the sampled local offsets. This preserves joint-segment
lengths, but is not a ball-aware IK solver, anatomical validation, or captured
hand motion. The thumb is unchanged. It does not alter gameplay.

For the shipped model's two synthetic sprint phases and a large (-80, 0, -80)
mm wrist offset, strength 2 reduced selected wider ball-overlap counts from
570/582 uncurled to 235/287, while selected finger self-overlap pairs rose
from 56/49 to 88/88. Wrist-to-index and wrist-to-thumb spans remain near bind,
but the wrist is still about 233 mm from the 110 mm sphere centre. At the
original wrist target, strength 2 still yields 3,140/3,166 wider overlaps;
at (-40, 0, -40) mm it yields 1,951/1,963. These sampled, overlapping triangle
counts are neither penetration depths nor contact area. The simple curl is not
suitable for gameplay or a rendered comparison yet; wrist placement, finger
articulation, thumb and surface contact must be solved together.

### Moving kick capture fixture

The manual visual workflow also records a scripted Meshy kick after a half-second
moving approach, with assist off and on: 30, 60 and 120 Hz side views and
30 and 60 Hz broadcast views. The overlapping cameras and rates help separate
frame-rate and camera effects instead of changing both at once.
`GF_KICK_REVIEW_MOVING=1` supplies the movement input without resetting possession
or skipping the rules. The fixture fails if the player did not move, lost the
ball before the kick, or did not release exactly once. It compares approach,
release and launch logs across the pair. `GF_KICK_REVIEW_FPS` selects 30, 60 or
120 simulation and recording frames per second; the workflow cases above are
captured by default. `GF_KICK_REVIEW_BROADCAST=1` uses the normal
broadcast camera instead of the close side camera. Compressed API previews remain
24 fps; full-rate recordings are in the workflow artifacts. These are scripted,
uncontested scenarios, not live match validation or a human quality verdict.

### Real-input carry and handpass review

The `GF_CARRY_REVIEW=1` recording fixture drives a short standing, jogging and
sprinting carry followed by a handpass input at 30 Hz. After initial setup it
never refreshes possession, steps or action time. The rules still count carry
steps and may interrupt the action; the fixture asserts possession at the
handpass input, four sampled actual drawn poses, and exactly one handpass
release. The headless model test executes the same input schedule through the
rules without rendering. `carry-review` in the manual visual workflow captures
a 30 fps video and publishes a compressed 24 fps, two-second preview from
1.7 seconds (jog-to-sprint and handpass). The full five-second video is an
artifact. Samples taken after drawing report wrist-to-ball-centre distances and
the minimum signed distance of ten distal finger *joint centres* to the ball
sphere. A negative number places a sampled joint centre inside the sphere; it
is not a mesh or triangle-surface clearance result. The pose must have actually
been drawn in that frame. These samples and an uncontested scripted close view
do not prove continuous clearance, good hand contact or match quality.

### Kick previews are cut around the release

The `kick-*` previews used to cut a fixed 1.7 seconds into the recording. That
constant was tuned around one fixture at one capture rate, and the moment the
ball leaves the boot is not constant: `KICK_REVIEW release` reports video 2.3333 s
at `GF_KICK_REVIEW_FPS=30`, 2.3500 s at 60 and 2.3583 s at 120, because the
fixture advances on simulation steps while the recording samples every rendered
frame. Any other scenario or rate moves the release again, so a fixed cut holds
a different amount of approach and follow-through in each row.

`KICK_REVIEW release` now also prints `video_t` (the frame divided by the
recording fps) and `fps`. `review_video_payload.py --kick-detail` takes
`--release-time` and centres its two-second window on that second, recording
`release_time` in the payload JSON; without one it keeps the old 1.7 s. The
kick-review and moving-kick jobs read the value from each capture's own log, so
every row in a comparison shows the same moment before and after the release.
For the current kick fixture that moves the cut from 1.70 s to 1.33 s: both
windows contain the plant, but the new one shows a full second of approach
before it and keeps the release at the midpoint rather than a third of the way
in. Previews remain
24 fps compressions of the capture: a review aid, not a measurement, with the
full-rate videos still in the artifacts.

### Foot probe targets the boot, not the body mesh

`visual-ab` and `jog-ab` failed from `dd7bb6c1` with "foot probe never sampled a
posed mesh", which read like the legs were not animating and was neither. The
probe picked the carrier's look and then searched only that look's first mesh -
the body part, where `foot_l` carries weight 0.035, under the 0.2 the picker
required. The boot part carries it at 1.000, so nothing was ever found and the
probe reported a failure instead of a measurement.

The picker now walks every mesh of the carrier's look and takes the most
foot-weighted vertex, preferring the lower (sole) vertex on a tie; the probe log
and the failure text carry look, mesh, vertex and weight, so a model change reads
as a number. `tests/foot_probe_tests.py` parses the GLB and the parts map and
asserts every look has a foot vertex above the threshold for both feet, plus that
the picker spans the look, so a future export fails in `make test` rather than in
a fifteen-minute render job.

## Learned matcher integration (#831, 2026-11-29)

The gait matcher (`mm_search`, `mm_search_trajectory`) and the action-entry
matcher (`ga_action_begin`) run through the shared `am_search_ex` from
`shared/arena_motion/learned_match.h`. Default behaviour is unchanged: with no
model registered the adapters pass `NULL`/`AM_MATCH_DATABASE` and the search is
exactly the legacy database cost (`am_search_if`). Registration happens once at
startup from `main.c`:

    --match-mode database|learned|hybrid   (default: database)
    --match-model <path>                   (default: ../shared/arena_motion/models/gait_v1.amlm)

The model is only loaded when the mode is not `database`; a missing or
licence-refused model logs a warning and falls back to database matching.
`tests/matcher_sim_tests.c` pins the contract: seeded 600-tick `game_update_two`
streams keep identical per-tick `game_state_hash` values with the matcher mode
flipped every tick, with and without the real model — the learned scorer is
presentation-side only and can never change simulation state.
