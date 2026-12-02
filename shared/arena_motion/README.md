# Arena Motion: portable C core (early stage)

A presentation-only C99 library, independent of raylib, Godot and sport rules.
It follows Arena FC's pose/trajectory matching approach; it is not EA HyperMotion
and does not link to or modify `arena-fc`. Compile `arena_motion.c` and include
`arena_motion.h`; link the platform math library where needed. The Gaelic game is
its first client, through a small adapter that preserves its existing gait matcher.

## Contract

- Rows contain an application-defined non-negative clip, category, ball state and
  action ID, clip time in seconds, and 24 raw-unit float features. The caller is
  responsible for using a consistent facing-root XZ coordinate system and for
  providing correct animation sample data. Row IDs are not portable between games.
- Features follow the layout used by Arena FC: left/right foot positions and
  velocities, root XZ velocity and yaw rate, predicted positions and facings at
  0.2, 0.4 and 0.6 seconds, and seconds until contact (1.5 means no contact).
  `am_build_features` implements its damped-pursuit query; it does not extract
  trajectories or poses from animation assets.
- Initialize, add validated rows, optionally change non-negative weights, and
  finalize to compute standard deviations. Queries use exact normalized weighted
  squared distance; specified IDs are hard filters, `AM_ANY` is a wildcard, and
  ties resolve in insertion order. Adding a row invalidates normalization.
- `am_action_time` maps an authoritative action clock to clip time while keeping
  the requested contact deadline. It has no gameplay side effects; a game must
  still own release, interruption, limb/ball alignment and timing policy.

`AMDatabase` owns a bounded array and is relatively large; allocate it statically
or on the heap. The caller owns all state; concurrent reads of a finalized,
unchanged database are safe. An application must validate its own asset skeleton,
feature meaning, ID mapping, contact metadata and provenance. The API does not
load or serialize data, choose animations, blend poses or provide IK.

Run the portable and Gaelic adapter tests with `make -C Gaelic_Football_3d test`.

For the full cross-language C99/raylib vs TypeScript/Three.js vs Python contract inventory, schema/API versions, shared parity vectors (`contracts/parity_vectors.json`), and explicit non-integration boundary (updating a C helper here is not automatic browser integration), see `docs/architecture/CROSS_LANGUAGE_MOTION_CONTRACT.md` (#499).

## Current integration limits

The Gaelic adapter now enables full 24-dimensional `am_init` weights and
queries 0.2/0.4/0.6 s damped-pursuit trajectories via `am_build_features` and
`mm_search_trajectory` by default (`--no-trajectory-match` opts out to 8-dim
foot-only matching for A/B comparison). Its in-place GLB still contains zero
root trajectories so no fabricated trajectory is passed off as captured motion.
The optional v3 cache includes handpass and solo entry metadata. Corpus quality
and provenance gates live in `manifest.py`, `rig_audit.py`,
`runtime_inventory.py`, and `corpus_audit.py`. See
`Gaelic_Football_3d/MOTION_MATCHING.md`.

`am_smooth` is a frame-rate-independent exponential scalar approach suitable
for presentation weights, such as fading an IK foot lock in and out; it is not
motion prediction or a learned model. See `RESEARCH.md` for external references
and the difference between their code and data licences.

`am_contact_drift_sample` is an optional renderer-independent diagnostic for
horizontal world-space contact-proxy drift. Call it once per sample and per
foot with positions, elapsed time and a caller-provided contact flag; divide
accumulated path distance by accumulated seconds to obtain mean speed. It
excludes intervals across contact gaps or invalid samples. It does not detect
contact, drive the simulation or correct animation, and results are only as
meaningful as the caller's positions and contact proxy.

`am_direction_angle` safely measures the angle between caller-supplied 3D
directions. It is usable for diagnostics such as comparing hand-joint segment
bends; it does not classify anatomical plausibility or inspect a skinned mesh.

`mesh_diagnostics.py` provides dependency-free CPU skinned-point, centroid and
sampled point-distance primitives for offline tooling in any game or asset
pipeline. Callers must supply compatible bind/pose matrices and meaningful
vertex sets. A positive sampled-point distance does **not** establish that mesh
triangles do not intersect, and these helpers do not assess hand anatomy.

`am_mirror_rotation_x` reflects a local quaternion across the caller's X
plane and normalizes it. The caller must establish compatible mirrored local
joint bases; the operation alone cannot establish skeleton symmetry or produce
an anatomically valid pose.

`am_rotation_compose_local` composes an axis-angle offset in a caller-defined
joint-local basis. It validates and normalizes inputs, but the caller must
choose an appropriate axis and angular limits. `mesh_diagnostics.py` also has
floating-point triangle overlap and broad-phase pair counting for offline
sampled-surface analysis. These are not exact predicates, swept collision or
full closed-volume containment tests.

`am_rotation_distance` returns shortest angular separation of normalized
quaternions, treating opposite signs as the same rotation. It can diagnose
frame-to-frame correction changes without depending on a renderer; it does not
on its own establish that a visible pose transition is smooth.

`am_guarded_fade` provides an immediate fail-closed reset while an effect is
forbidden and a bounded linear re-entry over a caller-chosen duration. It is
presentation-only math: callers must update/reset it across hidden or skipped
frames and decide which guards take priority over smoothing.

`mesh_diagnostics.point_triangle_distance` supplies floating-point
point-to-triangle distance for offline proximity checks, such as testing a
sphere against selected skinned triangles. It does not provide complete or
continuous collision detection; callers must select all relevant surfaces and
supply centers in the same coordinate system.
`mesh_diagnostics.select_influenced_triangles` selects triangles adjacent to
vertices with a chosen summed skin-bone weight. It can include seam vertices
and omit anatomy outside the selection; it is not a complete segmentation.
`mesh_diagnostics.joint_span_ratio` compares a pair of bone-origin positions
with a reference span. It is a geometric proxy, not a measure of skin strain
or a guarantee of anatomical plausibility.

`am_rebase_rigid_pose` maps a model/world-space child pose between parent
poses without changing its relative rigid transform. It normalizes xyzw
rotations and rejects invalid input; it does not handle scale, solve hand
articulation, infer contacts, or prevent collisions.

### Sampled action event diagnostics

`am_action_step_events` is a pure, sport-independent diagnostic for detecting
whether an observed clock interval crosses an event and/or its action end.
Both flags can occur in one update, which helps expose presentation sampling
risks. The caller supplies the clocks and event semantics; the helper does not
change simulation, trigger events, or claim a pose was rendered.

### Versioned diagnostics, inertialisation, IK math, paired timing & LOD (#297, #300–#303)

- **Versioned database stats (#297):** `AM_API_VERSION`, `AM_FEATURE_SCHEMA_VERSION`, and `am_database_stats` report row count, finalized flag, scale bounds, and database footprint without exposing internal mutators.
- **Critically-damped inertialisation (#300):** `am_inertial_start` / `am_inertial_advance` (scalar) and `am_inertial_quat_start` / `am_inertial_quat_advance` (shortest-path `xyzw` unit quaternion) provide C1 velocity-continuous, dt-independent transitions and fail closed on invalid/non-finite inputs.
- **Analytic two-bone limb IK (#301):** `am_solve_two_bone_ik` computes pole-aligned mid/end joint positions with reach-ratio clamping and collinear-pole fallback; callers own skeleton bone mapping and never write results back to gameplay state.
- **Paired interaction timing & relative alignment (#302):** `am_paired_sync_eval` and `am_paired_participant_pose` evaluate shared-anchor participant offsets and contact windows while rejecting inactive or missing-partner states.
- **Animation LOD & culling re-entry (#303):** `am_lod_config_default`, `am_lod_select`, and `am_lod_needs_reentry_blend` provide deterministic hysteresis-bounded LOD selection (`AM_LOD_FULL`, `AM_LOD_REDUCED`, `AM_LOD_CULLED`) and re-entry blend signalling.

### Opt-in real-input capture harness & synchronized trace validator (#622, #623)

- **Capture harness (`capture_harness.h`, `capture_harness.c`, `capture_runner.py`):** Provides deterministic input-replay orchestration (`AMCaptureConfig`, `AMCaptureHooks`, `am_capture_run`), `capture_manifest.json` (`am-capture-manifest-v1`) and `capture_summary.json` (`am-capture-summary-v1`) artifact output, plus reusable POSIX RGBA video pipe helpers (`am_capture_open_video_pipe`, `am_capture_write_rgba`, `am_capture_close_video_pipe`). Scenario inputs, acceptance checks, ball behavior, possession, legality, and animation fallbacks stay strictly client-owned.
- **Synchronized trace format & validator (`TRACE_SCHEMA.md`, `trace_validator.py`):** Defines `am-sync-trace-v1` keyed by simulation tick (`sim_tick`) and render sample (`sample_id`), keeping authoritative `client_events` separate from rendered `render_samples` pose/prop observations. Validates boundary separation, tick/time alignment, dropped/duplicate sample detection, and event-relative contact timing against client-supplied `expectations`, emitting separate per-mode (`default` vs `fallback`) JSON reports.

### Performance budgets & CI evidence contract (#641)

- **Shared budgets (`budget_targets.json`, `budget_audit.py`):** Gates per-player LOD0 triangle counts, GLB sizes, embedded animation/image payload budgets, runtime texture ceilings, and `shared/gaa/gaa_render_tier.h` tier parameters across `Gaelic_Football_3d`, `Hurling_3d`, and `aussies_rules_3d`.
- **Real-device acceptance & PR evidence (`docs/architecture/CI_EVIDENCE_CONTRACT.md`):** Distinguishes `ci_proxy_verified` (headless/SwiftShader/deterministic checks) from `gpu_real_device_verified` (requiring real hardware sign-off) and validates PR evidence JSON via `python3 shared/arena_motion/budget_audit.py --validate-evidence <file>`.


### Capture failure evidence (#636 follow-up)

`capture_runner.run_capture_job` treats a supplied `trace_path` as required:
missing or empty files fail even if the client exits zero. Omitting the argument
still supports log-only commands. An existing manifest must be a JSON object with
boolean `acceptance_passed: true`; malformed manifests fail rather than throwing
away the job result. A timeout returns code124 with `timed_out: true`, partial
stdout/stderr and structured errors; launch errors return127. The CLI writes a
requested summary for these failures and exits nonzero.

```
python3 shared/arena_motion/tests/test_capture_failures.py
```

This checks artifact existence, not trace validity or freshness. Call the shared
trace validator separately and use a fresh artifact directory per client/mode/run.
Scenario rules, contacts, animation fallback and normal gameplay remain unchanged.

Live smoke can be required with `AM_CAPTURE_REQUIRE_LIVE=1` (missing binaries then
fail, rather than skip). `AM_CAPTURE_TEST_OUTPUT=/fresh/empty/path` retains the four
Gaelic/Hurling default/fallback trace, manifest, log and validation report sets.
The directory must be empty to avoid accepting previous-run artifacts. Without
that variable the existing temporary-directory behaviour is preserved. Gaelic
motion CI builds both clients, requires this smoke, and archives
`shared-capture-default-fallback` with exact-head provenance and metric notices.
This remains headless `ci_proxy_verified` evidence, not GPU/human sign-off.

### Current programme routing

Live issue resync: #635 is the programme; #634, #636 and #641 are now closed.
#645 is the trajectory/corpus/Meshy–Sprite Forge export workstream, feeding
#637/#638 and #639:
- `am_extract_root_trajectory` / `am_build_clip_features` (`arena_motion.h`) extract
  24-dim `facing_root_xz` root trajectories for `authored_planar` clips while
  keeping `in_place` clips strictly zeroed (never fabricated); `Gaelic_Football_3d`
  uses this path in `buildMotionDatabase()`.
- `manifest.py` extracts and validates `root_trajectory` across all 101 clips in
  `manifests/*.manifest.json`, and `corpus_audit.py --json` enforces trajectory,
  contact, `LicenseRef-Owned-Meshy` provenance, GLB, and LOD/budget gates across
  Gaelic, Hurling, Aussie Rules, and Rugby.
- `docs/architecture/MOTION_EXPORT_PIPELINE.md` and
  `tests/test_sprite_forge_export_alignment.py` document and verify the offline
  Sprite Forge / Meshy -> GLB + manifest export alignment path.
#647 is the focused capture-failure hardening follow-up, not an asset-generation/trajectory PR.

Trace validation rejects non-finite numeric values anywhere in the input,
including joint positions, times and client thresholds. Python accepts NaN and
Infinity when decoding JSON; they must not bypass timing/distance comparisons.
Failure reports remain serializable as strict JSON. No schema version change,
threshold relaxation, fabricated observations or production fallback changes.
