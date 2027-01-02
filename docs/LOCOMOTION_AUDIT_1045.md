# #1045 locomotion audit — measured baseline and first fixes (2026-12-22)

Stage 2 slice 1 of the review programme. Tool: `shared/arena_motion/locomotion_audit.py`
(tests: `shared/arena_motion/tests/test_locomotion_audit.py`). All numbers below are
FK-measured from the shipped GLBs (foot/root world trajectories), because sidecar
`stride_m`/`cadence_spm` metadata is inconsistent between rigs (e.g. Hurling jog
claims 300 spm for a 0.83 s cycle; sprint clips carry no stride at all).

## Measured authored gait speeds (m/s, per-loop foot travel / duration)

| Game | jog | run | run_ball / carry | sprint clip |
|---|---|---|---|---|
| Gaelic (`gaelic_player.glb`) | 1.92 | 2.94 | 2.08 (`run_ball`), 2.44 (`mz_carry`) | `mz_sprint` 2.82 |
| Hurling (`hurler_home.glb`) | 2.55 | 8.06 (`sprint`, loops 2 gait cycles) | 6.38 (`solo_run`) | (is `sprint`) |
| Aussie (`afl_player.glb`) | 1.92 | 2.94 | 2.08 (`run_ball`) | `mz_aussie_sprint` 2.82 |

Sim speeds for context (Gaelic `game.c`): AI jog 5.8, carry 7.6, AI sprint 8.2, player sprint 9.0 m/s.
Authored max foot excursion (pre-stretch): Gaelic run already 42° from vertical; all shipped gaits ≤45°.

## Runtime paths (traced sim → clip → pose)

- **Gaelic/Hurling C**: `desiredClip` picks carrying→`run_ball`, turning→`sidestep`,
  else jog/run by speed (4.0 / 4.6 m/s). `locomotionRate` sets cadence from speed only
  (1.05+0.16v jog / 0.90+0.13v others, cap 2.15 loops/s); `strideScale` stretches foot
  targets via `stretchLeg` (2-bone IK, reach clamp 0.97·leg). Hardcoded authored cycle
  distances were stale ({0.77, 1.12, 0.90, 0.58} m vs measured {1.44, 2.08, 1.65, 1.96} Gaelic).
- **Aussie**: AME `playbackScale = clamp(speed/preferredSpeed, 0.45, min(2.8, strideLimit))`
  (`motionEngine.ts`) — speed-matched by design, but `preferredSpeed` values in
  `afl_clip_meta.py` were hand estimates (run 4.9 vs measured 2.94; run_ball 4.4 vs 2.08;
  `mz_aussie_sprint` 6.5 vs 2.82), so the engine under-cycled gaits at speed.

## Planted-foot slip model (before → after this change)

Slip = sim speed − covered speed (cadence × cycle distance × effective stride scale),
straight-line steady speed. **Before** (pre-fix formulas, audit JSON `coverage` at base SHA):

| v (m/s) | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 |
|---|---|---|---|---|---|---|---|---|---|
| Gaelic slip | −0.74 | +0.03 | +0.46 | +1.07 | +1.80 | +2.53 | +3.26 | +4.00 | +4.73 |
| Hurling slip | −1.57 | −0.91 | −0.25 | +0.20 | −2.49 | −2.12 | −1.75 | −1.38 | −1.01 |

Negative = feet cycle faster than ground speed (backward skating / moonwalking at walk
speeds — worst defect perceptually). **After** (fixed formulas in shipped code):

| v (m/s) | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 |
|---|---|---|---|---|---|---|---|---|---|
| Gaelic slip | 0.00 | +0.03 | +0.46 | +1.07 | +1.80 | +2.53 | +3.26 | +4.00 | +4.73 |
| Hurling slip | 0.00 | 0.00 | 0.00 | +0.20 | 0.00 | 0.00 | 0.00 | 0.00 | 0.00 |

Gaelic high-speed slip is **asset-bound**, not tuned away: no shipped Gaelic clip authors
above ~2.9 m/s (`mz_sprint` included), and honest anatomy (≤45° excursion, leg reach)
caps coverage near 4 m/s. Closing it needs sprint-speed authored clips from the
Sprite Forge pipeline (#691) — reported as a gap, not disguised.

## The near-split defect (user review: legs close to horizontal)

`stretchLeg` scaled the foot's forward offset, then clamped hip→foot *distance* to
0.97·leg. Length was preserved but **direction rotated** toward horizontal — the split
look. Authored run excursion is already 42° before any stretch. Fix (both C games +
Aussie plant-IK in `motionBinding.ts`): cap horizontal foot offset from the hip at
hip-height·tan(45°) before the reach clamp. Authored gaits (≤42°) are unaffected;
only stretched targets are limited.

## Fixes applied

1. **C games (mirrored)**: measured `locoCycleDist` table replaces stale authored
   constants; `locomotionRate` caps cadence at authored ground speed
   (`prefer ≤ speed/cycleDist`, floor 0.45 loops/s; rate floor 0.70→0.30 clip-s/s so
   slow gait isn't forced); `stretchLeg` 45° excursion cap. `desiredClip` stale comment
   replaced with measured values.
2. **Aussie**: `preferredSpeed` corrected to measured values for the pure gaits
   (jog 1.92, run 2.94, run_ball 2.08, `mz_aussie_sprint` 2.82) in `afl_clip_meta.py`;
   `afl_motion.json` + `afl_motion_features.json` regenerated with the deterministic
   builder (byte-reproducible; verified clean regeneration before the change);
   runtime-inventory SHA-256 entries refreshed. Plant-IK excursion cap added.
3. **Audit tooling**: `locomotion_audit.py` (FK measurement + runtime model) and
   `test_locomotion_audit.py` (6 tests, incl. the asset-bound Gaelic sprint slip
   asserted as a visible gap so it can't be silently tuned away).

## Verification (this machine: software renderers, 2-core sandbox — not GPU evidence)

- `python3 shared/arena_motion/tests/test_locomotion_audit.py` — 6/6 ✔
- `make test` Gaelic ✔ · Hurling ✔ (Gaelic suite caught the stale AFL asset hash;
  inventory updated minimally, 23 files verified)
- AFL: `tsc --noEmit` ✔ · full vitest **610 passed | 3 skipped** ✔
  (incl. locked `presentationIsolation`, `matchRecording`, `legIk`)
- Recordings (C recorder, broadcast path, seed 424242, 20 s @640×360/10 fps, before
  from clean worktree @ `60ad21b2`, after from this tree): both `complete=true`, and
  **sim/event trace hashes identical before vs after** — Gaelic
  `64a0005e…`/`625cf018…`, Hurling `c68f75b2…`/`67a1cef6…` — presentation-only proof.
  Commands: `tools/build_match_recorder_c.py --game all --work-dir <dir>` then the
  binary with `--record-match … --record-seconds 20 --record-fps 10 --seed 424242
  --record-camera broadcast`.
- No close-up camera exists in the recorder (broadcast path only), so per-action
  close-ups remain a tooling gap; numeric foot-trajectory metrics are the evidence
  here, and human review of continuous footage is still required (§ acceptance).

## Known gaps (not fixed here, do not read as done)

- **Gaelic sprint-speed authored clips missing** — coverage ceiling ~4 m/s honest.
  Needs Sprite Forge generation at speed (#691 / #1046 follow-up).
- **Aussie skill-coupled gaits unmeasured-as-gaits**: `solo`, `solo_left`, `toe_lift`
  (1 detected step/loop — bounce-skill clips), `kick_run` (meta 4.6 vs measured 2.69),
  `mz_aussie_sidestep` (2.5 vs 1.33). `preferredSpeed` left as-is; contact timing for
  these belongs to #1046/#1047 skill slices.
- **Backward/lateral locomotion selection in C games**: `mz_backpedal` exists but
  `desiredClip` never selects a backward clip (facing is implicit in sim position);
  turning uses `sidestep`. Canonical-set item remains open.
- **Gaelic referee/replay character** used separate stale authored constants
  `{1.02, 1.58}`; separate path was flagged for follow-up.
  - Corrected: Gaelic referee/replay now uses `locomotionRate(rs, clip)` from the
    same measured `locoCycleDist` table used by the in-match player path.
- **Gaelic authored backpedal**: `mz_backpedal` is now selected explicitly for
  backward facing-space velocity when the clip is present. Hurling has no
  backward-specific clip and continues to report the fallback rather than
  inventing backward motion metadata.
- Transition pops / inertialisation, arm swing, head stabilisation, knee-inversion
  measurement at runtime: not in this slice; the audit tool measures authored
  excursion and coverage, not posed-knee angles in-engine. Foot-probe runtime
  reporting (`probeFoot`) exists for kicks; extending it to gait slip is next.

## Correction (2026-12-23): hurling was measured on the spare model

The hurling rows above came from `hurler_home.glb`. Matches use `hurler_squad.glb`, whose Meshy sprint covered only
1.48 m per loop, so capping cadence with the 4.84 m figure left a 9 m/s sprint covering 2.7 m/s. Animations were also
read at 30 frames per second when raylib bakes 60, so loops ran at half speed (`ANIM_FPS` in `Hurling_3d/src/main.c`).

The squad now has captured runs: jog 2.70 m, sprint and solo run 3.54 m of ground per loop. Slip is within 0.1 m/s from
2 to 6 m/s, 0.6 at 7, 1.1 at 8 and 1.7 at 9. The audit reads the squad file.
