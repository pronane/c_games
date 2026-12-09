# Cross-Language Motion & Diagnostics Contract (#499 / #548)

This document inventories the **TypeScript / Three.js** (`aussies_rules_3d/`), **C99 / raylib** (`shared/arena_motion/`, `Gaelic_Football_3d/`, `Hurling_3d/`), and **offline Python** (`shared/arena_motion/*.py`) motion and diagnostics interfaces. It extends [MOTION_CONTRACT.md](./MOTION_CONTRACT.md) (`#548` conformance subset v1) and [SHARED_MOTION_OWNERSHIP.md](./decisions/SHARED_MOTION_OWNERSHIP.md) (`#408`).

> **Core boundary:** Updating or adding a C helper in `shared/arena_motion/` is **not** automatic browser integration. `aussies_rules_3d/` runs an independent TypeScript/Three.js stack; no C helper reaches the browser unless explicitly ported/wired in TypeScript (and unit/render-tested there) or bridged via an explicit, approved ABI.

---

## 1. Units, Axes, Time, Identifiers & Unknown Metadata

| Axis / Property | C99 Core (`shared/arena_motion`) | TypeScript / Three.js (`aussies_rules_3d`) | Notes & Ownership |
|---|---|---|---|
| **Length / velocity / angular rate / time** | Metres (`m`), `m/s`, `rad`, `rad/s`, seconds (`s`) | Metres (`m`), `m/s`, `rad`, `rad/s`, seconds (`s`) | Identical SI units across C, TS, and `am-sync-trace-v1`. |
| **Coordinate space** | Right-handed Y-up; `facing_root_xz` (`+Z` forward, `+X` lateral, `+Y` up) | Right-handed Y-up (`THREE.Vector3`, `rotation.y` yaw); `facing_root_xz` (`+Z` forward, `+X` lateral, `+Y` up) | Caller owns world-to-`facing_root_xz` basis conversion and mirror-sign handling. |
| **Row / clip time** | `AMRow.time` (`float`, seconds `>= 0`); `am_action_time` in seconds | `MotionFeatureRow.phase` (normalized `[0, 1)`); `ClipMeta.duration` in seconds | Convert via `phase * duration` rather than comparing raw values. `am-sync-trace-v1` uses `sim_tick` (int) + `sim_time` (`s`). |
| **Identifiers** | Non-negative `int`: `clip`, `category`, `ball`, `action`; wildcard `AM_ANY = -1` | String `clipId`, `ClipCategory`, `BallState`, `styleTag`; exclusion tag `"dedicated"` | Opaque client vocabularies; never hardcode sport action names into `shared/arena_motion/`. |
| **No-contact / unknown contact** | `AM_NO_CONTACT = 1.5f` (`feature[23]`); `am_build_features` **rejects** (`0`) `time_to_contact < 0` and clamps `> 1.5f` to `1.5f` | `NO_CONTACT = 1.5` (`feature[23]`); `buildFeatures` clamps both `< 0` and `> 1.5` to `1.5`; `ClipMeta.contactFraction = -1` denotes unknown/unauthored contact | Explicit C-vs-TS divergence on negative `time_to_contact` (`0` return vs clamp to `1.5`), pinned in `parity_vectors.json`. Never fabricate contact timings. |
| **Missing trajectory metadata** | `am_extract_root_trajectory` returns `0` on invalid input; classifies `< 0.05 m` as `in_place` (`*out_is_authored_planar = 0`) | `afl_motion_features.json` requires 24 finite features; `MotionDatabase.parse` throws `MotionFormatError` on non-finite/mismatched fields | `MANIFEST_SCHEMA.md` uses `root_trajectory.status`: `"authored_planar" \| "in_place" \| "missing"`. |
| **Unknown categories / schemas** | `am_add` rejects negative IDs or non-finite floats (`0`); `am_search` returns `-1` on invalid/empty/miss | `parseClipManifest` / `MotionDatabase.parse` throw `MotionFormatError`; `trySearch` returns `null` on miss | Never coerce unknown categories or schemas silently. |
| **Diagnostics missing pose** | `capture_harness.h`: `pose_drawn` boolean (`0`/`1`), explicit failure evidence JSON | `tools/export_sync_trace.mjs` throws if `tracePose` is missing (`pose_drawn` must be boolean) or `events` history is truncated; `joints` stays `{}` until sampled | Missing observations are rejected or explicitly flagged, never synthesized from sim state. |

---

## 2. Schema & API Version Matrix

| Artifact / Interface | Version Constant / Field | Scope & Meaning |
|---|---|---|
| `shared/arena_motion/arena_motion.h` | `AM_API_VERSION = 2u` | C99 presentation-only motion library API version. |
| `shared/arena_motion/arena_motion.h` | `AM_CACHE_VERSION = 1u` | Meaning of the bytes a client cache stores for this core (row layout, embedded feature layout, action-row fields). A cache that records a different value is rejected and rebuilt; a client's container revision is separate. |
| `shared/arena_motion/arena_motion.h` | `AM_FEATURE_SCHEMA_VERSION = 1u` | C `AMDatabase` raw-unit `AMRow` layout (`time` in seconds; runtime variance scaling computed at `am_finalize`). |
| `aussies_rules_3d/src/motion/motionFeatureLayout.ts` | `SCHEMA_VERSION = 2`, `DIMENSIONS = 24` | Baked `afl_motion_features.json` layout (`version = 2`, `featureSchemaVersion = 2`, baked z-score `mean`/`stdDev`, normalized `phase`). |
| `aussies_rules_3d/src/motion/clipMeta.ts` | `afl_motion.json` `version = 1` | Client clip metadata (`49` clips = `32` base + `17` owned `mz_aussie_*`, `contactFraction = -1` for unauthored contacts). |
| `shared/arena_motion/MANIFEST_SCHEMA.md` | `schema_version = "1.0.0"` | Cross-sport manifest contract (`aussie_rules`, `gaelic`, `hurling`, `rugby`) with provenance + extracted `root_trajectory`. |
| `Gaelic_Football_3d/src/motion_cache.c` | `.gfmotion` container `v5` (`48`-byte header; gait rows `8 + 4*AM_DIMENSIONS`, action rows `20 + 4*MM_DIMS + 4`) | Client-local binary cache for `in_place` Gaelic locomotion (`feature[8..22] == 0` enforced). Header layout is documented in `motion_cache.h`; `MM_CACHE_CONTAINER_VERSION` covers the framing and `AM_CACHE_VERSION` covers the meaning of the rows. |
| `shared/arena_motion/TRACE_SCHEMA.md` | `schema_version = "am-sync-trace-v1"` | Synchronized `client_events` + `render_samples` diagnostic trace across Gaelic, Hurling, and Aussie Rules. |
| `shared/arena_motion/budget_targets.json` | `schema_version = "1.0.0"` | Per-client GLB / triangle / texture / tier budgets audited by `budget_audit.py`. |
| `shared/arena_motion/contracts/parity_vectors.json` | `contract_version = "1.0.0"` | Language-neutral C / TS parity fixture vector file. |

---

## 3. Interface Inventory & Ownership Table

| Domain | C / raylib (`shared/arena_motion` & C clients) | TypeScript / Three.js (`aussies_rules_3d`) | Offline Python (`shared/arena_motion`) | Owner & Integration Status |
|---|---|---|---|---|
| **24-dim Query Builder** | `am_build_features` (`arena_motion.h`) | `buildFeatures` (`motionQuery.ts`) | `manifest.py` / `corpus_audit.py` | **Tested C/TS parity subset** (`parity_vectors.json`, `contract_probe.c` ↔ `motionParity.spec.ts`). |
| **Feature Layout & Weights** | `am_init` weights (`arena_motion.c`) | `NAMES`, `groupWeights()`, `TRAJECTORY_TIMES` (`motionFeatureLayout.ts`) | `afl_motion_features.json` baker | **Tested C/TS parity subset** (exact 24 weights & `[0.2, 0.4, 0.6]` s). |
| **Database Search** | `am_add`, `am_finalize`, `am_search`, `am_search_if`, `am_database_stats` | `MotionDatabase.parse`, `trySearch` (`motionDatabase.ts`) | — | **Partial parity**: weighted L2 & category filter match; C uses raw + variance scaling, TS uses baked z-score + switch/temporal/`dedicated` policy. |
| **Playback & Clock Mapping** | `am_action_time`, `am_action_step_events`, `am_loop_advance` | `MotionEngine.update`, `MotionState` (`motionEngine.ts`, `motionState.ts`) | — | **Client-owned policy**: TS clock/phase policy differs from C `am_action_time`; no automatic equivalence claimed. |
| **Scalar Exponential Approach** | `am_smooth` (`arena_motion.h`) | `smoothToward` (`legIk.ts`) | — | **Tested C/TS parity** (`parity_vectors.json`), **browser-unwired** in `aussies_rules_3d` (`legIk.ts` not wired into `src/render/`). |
| **Two-Bone Limb IK** | `am_solve_two_bone_ik` (`arena_motion.h`) | `solveTwoBoneIK`, `legPole`, `strideLimit`, `updatePlantSide` (`legIk.ts`) | — | **Tested math parity** when passing equivalent pole point (`parity_vectors.json`); **`legIk.ts` NOT wired** into Three.js render path (`docs/MOTION_IK.md`). |
| **Inertialisation & Paired Sync** | `am_inertial_*`, `am_paired_sync_eval`, `am_paired_participant_pose` | *None in TS* | — | **C-only (`shared/arena_motion`)**: used by C tests/clients; **NOT integrated** into `aussies_rules_3d` browser runtime. |
| **Root Trajectory Extraction** | `am_extract_root_trajectory`, `am_build_clip_features` | *Consumes offline baked `afl_motion_features.json` only* | `manifest.py:extract_root_trajectory` | **Shared C + Python**: Gaelic headless/corpus gates; Aussie runtime consumes pre-baked JSON. |
| **LOD Selection & Mesh Visibility** | `am_lod_config_default`, `am_lod_select`, `am_lod_needs_reentry_blend` | `collectLodKits`, `pickLodLevel`, `LOD_DISTANCES` (`src/render/lod.ts`) | `budget_audit.py` | **Independent client policy**: Aussie Three.js visibility toggles `_lod1`/`_lod2` nodes (`gaelic_player.lod.glb` unshipped). |
| **Gaelic / Hurling C Adapters** | `Gaelic_Football_3d/src/motion_match.{h,c}` + `motion_cache.c`; `Hurling_3d/src/motion_bridge.{h,c}` | *N/A* | `corpus_audit.py`, `test_sprite_forge_export_alignment.py` | **Sport-client owned**: Gaelic & Hurling adapters wrap `AMDatabase` without leaking sport rules into `shared/arena_motion`. |
| **Synchronized Trace Diagnostics** | `capture_harness.{h,c}`, `capture_runner.py` | `tools/export_sync_trace.mjs`, `tools/validate_sync_trace.py` | `trace_validator.py` (`am-sync-trace-v1`) | **Active cross-client contract**: validated in CI (`aussies-rules-pressure-baseline.yml`, `tests/syncTraceAdapter.spec.ts`, `tests/test_trace_validator.py`). |
| **Corpus & Budget Auditing** | — | `scripts/check.mjs`, `tests/ownedClips.spec.ts` | `corpus_audit.py`, `budget_audit.py`, `rig_audit.py`, `mesh_diagnostics.py` | **Active cross-client contract**: runs in `sports-baseline-traces.yml`, `gaelic-motion.yml`, and `aussies-rules-motion-ab.yml`. |

---

## 4. Shared Parity Fixtures & Verification Commands

All shared C/TS test vectors live in [`shared/arena_motion/contracts/parity_vectors.json`](../../shared/arena_motion/contracts/parity_vectors.json) and are executed by:
1. **TypeScript (always runs in `npm test` / `node scripts/check.mjs`)**: `aussies_rules_3d/tests/motionParity.spec.ts` validates layout, weights, query cases, negative-`timeToContact` clamp semantics, search, `smoothToward`, `solveTwoBoneIK`, and malformed schema rejection against `parity_vectors.json`.
2. **C99 + TS cross-check (runs in `.github/workflows/sports-baseline-traces.yml` and locally with `cc`)**:
   ```bash
   cc -std=c99 -Wall -Wextra -Werror -Ishared/arena_motion \
     shared/arena_motion/tests/contract_probe.c shared/arena_motion/arena_motion.c \
     -lm -o /tmp/motion-contract
   cd aussies_rules_3d && MOTION_CONTRACT_PROBE=/tmp/motion-contract npx vitest run tests/motionParity.spec.ts
   ```
3. **Python ctypes ↔ C fixture subset (Linux, C compiler)**:
   ```bash
   python3 shared/arena_motion/tests/test_python_parity.py
   ```
   It executes the actual C core and compares fixture values and the native C
   probe. Python owns memory; bind only to a matching C header/ABI. The core
   returns row indices, not sampled poses.
4. **C99 core & sync-trace unit tests**:
   ```bash
   cc -std=c99 -Wall -Wextra -Werror -Ishared/arena_motion \
     shared/arena_motion/tests/arena_motion_tests.c shared/arena_motion/arena_motion.c \
     -lm -o /tmp/arena_motion_tests && /tmp/arena_motion_tests
   cd aussies_rules_3d && npx vitest run tests/syncTraceAdapter.spec.ts tests/currentStatusDoc.spec.ts
   ```
5. **C99 goldens (runs in `make -C Gaelic_Football_3d test` and the traces workflow)**: `shared/arena_motion/tests/test_parity_vectors.py` runs `contract_probe.c` and asserts the file's own `expected` vectors, `expected_match_index`, the miss sentinels and the documented negative-`time_to_contact` divergence. The cross-check above compares C to TS; this separately checks the C probe against recorded expected values. The Python fixture test also consumes the fixture inputs.

---

## 5. Remaining Limitations

- **Browser runtime stays TypeScript:** `aussies_rules_3d` does not execute `shared/arena_motion` C or WASM in production (`#580` tracks any future production-scale WASM evaluation).
- **No C#-to-TS execution in Linux/sandbox:** `.NET` / Godot (`arena-fc/`) parity remains verified in Arena FC CI (`arena-fc-tests.yml`), not inside `aussies_rules_3d` Vitest runs.
- **Unwired helpers:** `legIk.ts` (`solveTwoBoneIK` / `updatePlantSide` / `strideLimit`) and C `am_inertial_*` / `am_paired_*` / `am_lod_*` remain unwired from the Aussie Three.js render loop until visual/GPU sign-off (`#484`, `#503`).
- **Sync trace depth in Aussie:** `aussies_rules_3d/tools/export_sync_trace.mjs` currently exports root/ball positions (`pose_drawn` + empty `joints: {}`) for default captures only; per-joint bone sampling and default-vs-fallback trace comparison remain follow-up work.

## Gaelic client cache v5 (container is client-owned; payload meaning is shared)

`Gaelic_Football_3d/src/motion_cache.c` is authoritative. Integers and
IEEE-754 binary32 values are little-endian. The 48-byte header contains magic
`GFMOTION` (8 bytes), container version u32 (4), caller extraction version u32,
FNV-1a 64 model-file fingerprint, locomotion count u32, action count u32,
FNV-1a 64 of the encoded row payload, `AM_CACHE_VERSION` u32, and a reserved u32
that must be zero. Each locomotion row is 104 bytes: u32 clip, f32 time, and 24
f32 features. Each action row is 56 bytes: four u32 IDs (clip, limb, ball,
action), f32 time, eight foot features and f32 time to contact. Omitted action
dimensions 8-22 must be zero in the database.

The loader rejects unsupported float formats, bad magic or versions, a
mismatched `AM_CACHE_VERSION` or nonzero reserved word, model fingerprint
mismatch, invalid counts, malformed/nonfinite values, wrong payload hash,
truncation, trailing bytes, and failed finalization; it clears both databases on
failure. Older containers (v3/v4) are rejected, not migrated, so they must be
rebuilt with the client. FNV is an integrity check, not authentication. The
container framing and extraction version stay client-owned and are not an
AME-wide cache ABI, while `AM_CACHE_VERSION` pins the *meaning* of the stored
rows to this core revision.

## Opaque FFI database boundary (ABI v1)

`shared/arena_motion/arena_motion_abi.h` is an additive database interface with
an opaque allocation, fixed-width identifiers, 24-element caller-owned float
arrays and explicit status codes. ABI and feature-schema versions are queried
before allocation. It wraps the same C core; it neither samples animation poses
nor changes any game's simulation. Native C and Python ctypes tests exercise
add/finalize/search/row retrieval against the same fixture, and CI compiles the
native tests on Linux and Windows. The Windows job also builds a DLL; it does not
claim to validate a Python Windows binding or bit-identical outputs across OSes.
See the README for ownership, concurrency, build commands and v1 change policy.

## Cross-platform probe evidence

`.github/workflows/ame-cross-platform-parity.yml` builds the same native
`contract_probe.c` on Linux and Windows, compares all JSON fields at absolute
`1e-5` tolerance, and checks the Linux probe against the committed goldens.
This covers only the probe's fixed inputs and reported values. It is not a proof
of bit-identical floating-point results, general simulation determinism, or
skeletal pose parity across platforms. The separate C/Python and C/TypeScript
fixture tests cover their documented subsets and divergences.

The fixed C/Python search fixture also verifies the selected clip identifier,
entry timestamp and contact-aligned playback timestamp against recorded
expected values. These are animation-entry metadata, **not** sampled joint
transforms: skeletal pose evaluation remains client-owned and is not covered
by this fixture. Python exercises the C core via ctypes, not an independent
motion-matching implementation.

## C search normalization and reference oracle

The machine-readable `c_search_contract` in `contracts/parity_vectors.json`
records the C database's population variance divisor, per-dimension floors,
weighted squared distance, hard filters and insertion-order tie break. The
fixture weights and 24 named dimensions are in `feature_layout`. The
`test_search_contract.py` Python reference independently computes the scales
and costs for seeded finite inputs and compares them to the real C database,
including wildcard, missing-filter and equal-cost cases. It is not a proof of
universal determinism or equivalence to the separately implemented TypeScript
search policy, and does not exercise skeletal pose sampling.

## C event-clock boundary semantics

`am_action_time` maps nonnegative action elapsed time to clip seconds: before
`deadline`, `entry + (contact - entry) * elapsed / deadline`; at and after the
boundary, `min(clip_end, contact + (elapsed - deadline) * rate_after)`. Inputs
must be finite with `deadline > 0`, `0 <= entry <= contact <= clip_end` and
`rate_after >= 0`. It does not decide when the simulation releases the ball.

`am_action_step_events` only reports crossings in `(before, after]`: bit
`AM_STEP_EVENT` for the event, `AM_STEP_END` for the end. Starting exactly on
a threshold does not emit that threshold, so an event at time zero is not
reported by this helper. The caller owns initial-event handling, event types
and simulation state. Manifest `ball_contact_frac` and `footsteps_frac` are
clip-relative metadata; absent values stay absent, not inferred by this helper.
These rules do not assert equivalence with TypeScript's client clock policy.

## Selected Gaelic pose fixture (raylib 5.5)

`make -C Gaelic_Football_3d test-motion-model` runs
`tests/ame_pose_parity_tests.py`. A fixed two-row database is independently
constructed through C and Python ctypes; both must select the Gaelic `run`
entry at 0.5 seconds. The headless C client then uses its actual `sampleClip`
path, and Python independently reads the shipped GLB and evaluates its joint
hierarchy. All 52 model-space joint transform matrices are compared within an
absolute `5e-4` per-element tolerance. This is a headless selected-entry and
pose fixture, not visual acceptance, simulation authority, a pose API in the
core, or evidence for every animation and platform.

Raylib 5.5 bakes GLB poses at 17 ms per frame, whereas the Gaelic sampler
indexes them at 60 Hz. The fixture selects exactly frontend frame 30 and
compares its pose with the GLB at 0.510 s; it does not assert arbitrary-time
interpolation parity or hide the clock difference. The Python binding calls
the same C matcher; only the GLB pose evaluator is independent. Windows,
raylib 6, other models and clips require separate evidence.
