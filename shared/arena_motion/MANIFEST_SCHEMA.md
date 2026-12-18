# Shared Arena Motion Manifest (`arena-motion-manifest` v1)

Unified sport animation manifest bridging **Sprite Forge** (`game_packs/`,
`game_packs/meshy/`, `motion_library_owned/`, `motion_library/`), **Arena FC**,
and the C/TypeScript sport clients (`Gaelic_Football_3d`, `Hurling_3d`,
`aussies_rules_3d`, `shared/arena_motion`).

## Top-Level Schema

```json
{
  "format": "arena-motion-manifest",
  "version": 1,
  "sport": "gaelic",
  "sport_label": "Gaelic football",
  "clip_prefix": "mz_gaelic_",
  "pack_source": "sprite_forge/game_packs/gaelic.json",
  "meshy_source": "sprite_forge/game_packs/meshy/gaelic.json",
  "clips": [ ... ]
}
```

## Clip Entry Schema

| Field | Type | Description |
| --- | --- | --- |
| `id` | string | Unique move name within the sport pack (e.g. `"hand_pass"`, `"shoot_goal"`). |
| `clip_id` | string | Resolved clip asset name (e.g. `"mz_gaelic_hand_pass"`, `"idle_athletic"`). |
| `sport_profile` | string | Sport profile identifier: `"gaelic"`, `"hurling"`, `"aussie_rules"`, `"rugby"`. |
| `category` | string | Pack category (`"Locomotion"`, `"Kicking"`, `"Passing"`, `"Goalkeeping"`, etc.). |
| `loop` | bool | Whether the clip is authored to loop cleanly. |
| `frames` | int | Target frame count from the sport pack. |
| `fps` | number | Playback frame rate from the sport pack. |
| `duration_s` | number | Authoritative clip duration in seconds (from the resolved clip JSON or `frames / fps`). |
| `root_motion` | string | `"authored_planar"` only if measured root `pos` XZ displacement >= `0.05` m; otherwise `"in_place"`. Never fabricated. |
| `root_displacement_m` | number | Measured Euclidean XZ travel of `keys[*].pos` (`0.0` when `in_place`). |
| `root_trajectory` | object | Root-motion trajectory samples for matching (#692/#645): `space` (must be `"facing_root_xz"`), `times_s` (must be `[0.2, 0.4, 0.6]`), `samples` (strictly ascending `sample_u` in `[0,1]`; each with 3 local `offsets_xz` `[x,z]` pairs and 3 unit `facings_xz` `[sin,cos]` pairs). `in_place` clips carry exactly one strictly-zero sample; `authored_planar` clips carry non-zero measured-or-declared travel (the documented #692 walk/run synthesis is declared, not fabricated). |
| `events` | object | Normalized `[0..1]` fractions (`ball_contact_frac`, `hit_start_frac`, `hit_end_frac`, `footsteps_frac`); `-1.0` when absent. |
| `seconds_until_contact` | number | Contact offset in seconds (`duration_s * ball_contact_frac`) matching `shared/arena_motion/arena_motion.h` feature `[23]`, or `1.5` sentinel when there is no ball/hit contact. |
| `clip_path` | string | Workspace-relative path to the clip JSON when backed by a library file, or `""` if procedural fallback. |
| `clip_sha256` | string | SHA-256 of exact resolved clip JSON bytes, or `""` for a procedural fallback. |
| `meshy` | object \| null | Meshy prompt/mode metadata from `game_packs/meshy/<sport>.json` when applicable. |
| `provenance` | object | **Required**. Must include `origin`, `source`, `licence_spdx`, `redistribution` (`"yes"` required by strict validation), `author`, `source_url`, `notes`. Entries missing provenance or licence metadata fail validation. |


## Trajectory and contact gates (#645)

`python3 shared/arena_motion/corpus_audit.py` fails closed on manifest-layer
trajectory and contact metadata problems, in addition to the provenance and
rebuild checks above:

- **Structural trajectory gate** (`audit_trajectory_contact`): `root_motion`
  must be `authored_planar`/`in_place`; `root_trajectory` must match the pinned
  space/times contract with finite, unit-facing samples; `in_place` clips carry
  exactly one strictly-zero sample and stay below the `0.05` m threshold;
  `authored_planar` clips carry non-zero samples and `root_displacement_m`
  >= `0.05` m.
- **Paired contact gate**: `events` must carry `ball_contact_frac`,
  `hit_start_frac`, `hit_end_frac` and `footsteps_frac` with values in
  `[-1, 1]` (footsteps in `[0, 1]`); hit windows must be ordered;
  `seconds_until_contact` must equal `duration_s * ball_contact_frac` (or the
  `hit_start` fallback) rounded to 4 dp, or the `1.5` sentinel exactly when
  there is no contact. Declared-missing contact (`-1` / sentinel) is valid
  data, not a gap — nothing is ever fabricated to satisfy a gate.
- **Coverage gap gate** (`fail_on_manifest_metadata_gaps`): manifest clips in
  contact/hit/footstep categories without measured metadata fail unless
  explicitly exempted per clip (`hold`, `carry`, stationary `in_place` ids).
  `missing_in_glb` (gradual GLB bake-in) and the runtime fallback tables
  (`afl_motion.json`, `meshy_clips.json`) stay report-only — they are the
  documented migration/fallback layers.

`--report PATH` writes a machine-readable JSON gate report including the exact
`git_commit` (GITHUB_SHA in CI), the gate summary and the full per-clip
coverage listing; the motion-runtime-benchmark workflow uploads it as the
`corpus-quality-report` artifact.

## Provenance gate (#296)

The generator must not assign the starter-library licence to a resolved file
from `motion_library_owned/` when its explicit `licence` object is missing.
Strict validation requires an affirmative redistribution declaration; `unknown`
is not permission. The existing starter-library licence and procedural fallback
still apply within their own path. These checks validate declarations, not legal
ownership or authenticity.

The sports baseline workflow rebuilds and strictly validates all four manifests
when the generator, motion libraries or pack inputs change. This is scoped to
resolved library clips; it does not inventory every shipped runtime GLB or catch
unreferenced files. Skeleton mappings and full runtime asset inventory remain open under #296.

`python3 shared/arena_motion/manifest.py --check` verifies the checked-in hashes
against source files and compares each tracked manifest to a fresh rebuild.
For intentional source edits, regenerate with `--write` and review the resulting
diff. A hash detects byte changes; it does not establish licence or authenticity.
The digest is additive metadata in v1 and does not change runtime row layout. No runtime assets or fallbacks change.

## Shipped squad skeleton audit (#296)

Run `python3 shared/arena_motion/rig_audit.py`. The two shipped 52-joint squad
GLBs pass structural checks against selected `findBone` bindings in Gaelic's
`src/main.c` and the optional plant IK bindings in Aussie's
`src/render/motionBinding.ts`. The gate checks joint membership, index/name
uniqueness, direct limb chains, finite joint node transforms, and the inverse
bind accessor declaration. The separate Aussie `player.glb` has 19 joints and
is not asserted to implement the 52-joint squad contract. This is not a full
retargeting or mesh/animation validator: inverse bind binary values, animation
channel compatibility, optional/downloaded models and full inventory are not
covered. No loader or fallback changes.

## Shipped runtime inventory (#296)

`runtime_inventory.json` records every scoped GLB/glTF, JSON, parts sidecar and
motion cache under Gaelic `assets/models/` and Aussie `public/assets/` in a
clean checkout. `runtime_inventory.py` rejects unlisted, missing, or changed
files. Static ball and stadium models are recorded as exclusions rather than
silently skipped. Source templates outside these runtime roots and optional
build outputs not shipped in the repository are outside this gate. Run on a
clean checkout so locally generated caches are not mistaken for shipped files.

`evidence-recorded` only means a source ledger or producer documentation was
located; it does not grant permission. All scoped entries remain blocked for
new derived use in this inventory. Current loading and fallback behavior is unchanged.

## Unified corpus audit (`corpus_audit.py`)

Run `python3 shared/arena_motion/corpus_audit.py` (or `--json` for machine-readable CI output) and `python3 shared/arena_motion/tests/test_corpus_audit.py` to enforce all quality and provenance gates together:
- Manifest SHA-256 verification, strict provenance (`licence_spdx`, `origin`, `source` non-empty and not `"unknown"`, `LicenseRef-Owned-Meshy` for `mz_*` owned clips, `redistribution == "yes"`), `root_trajectory` (`facing_root_xz` at `t = [0.2, 0.4, 0.6]` s with unit facing directions and strictly zeroed offsets on `in_place` clips), keyframe timestamp monotonicity, finite bone transforms, and `[0, 1]` contact bounds.
- 52-joint squad GLB rig verification (`rig_audit.py`) on `gaelic_player.glb` and `aussies_rules_3d/public/assets/gaelic_player.glb` plus 18-joint Hurling GLB (`hurler_squad.glb`) animation audit: finite animation keyframe times/transforms, non-degenerate quaternions, and `in_place` locomotion displacement `< 0.05` m (no fabricated root motion).
- Baked AFL feature table (`afl_motion_features.json` schema v2, 24-dim finite features, unit-norm trajectory directions, unique `(clipId, frameIndex, category, ballState, styleTag)` row keys, `contactFraction` bounds, and `afl_owned_motion_sources.json` completeness).
- Runtime inventory SHA-256 verification (`runtime_inventory.py`) and per-client triangle/file-size/VRAM budget gates (`budget_audit.py`).
- Offline Sprite Forge / Meshy export alignment (`tests/test_sprite_forge_export_alignment.py`) and `docs/architecture/MOTION_EXPORT_PIPELINE.md`.

## Corpus growth readiness (#384, #634)

- **Minimum viable clip set**:
  - *Locomotion*: `idle`, `walk`, `jog`, `sprint`/`run`, `sidestep`, `carry` (`run_ball`), plus authored turn/cut variants (`turn_l`, `turn_r`, `stop`).
  - *Core sport actions*:
    - Gaelic: `hand_pass`, `solo`, `bounce`, `kick_run`, `kick_place`, `kick_out`, `pickup`, `catch`, `tackle_reach`, `dive_save`.
    - Hurling: `strike`, `hand_pass`, `solo_run`, `pickup`, `hook`, `block`, `catch`, `dive_save`.
    - Aussie Rules: `drop_punt`, `handball`, `bounce`, `mark`/`speccy`, `pick_up`, `ruck_tap`, `snap`, `shepherd`, `smother`, `tackle`.
- **New owned clip inclusion checklist**:
  1. Verified contact frame / window in `[0, 1]` (`ball_contact_frac`, `hit_start_frac..hit_end_frac`) or explicit `-1.0` (`AM_NO_CONTACT`).
  2. Leg/knee sanity verified (`newly_overextended == 0` and no backward knee pole in `motion_headless` / `legIk`).
  3. Foot plant phase / non-sliding check (`am_contact_drift_sample`).
  4. Root trajectory explicitly marked `"authored_planar"` (when `>= 0.05` m measured displacement) or `"in_place"` (never fabricated).
  5. Explicit non-`"unknown"` `licence` (`spdx`, `origin`, `source`, `redistribution == "yes"`), pinned in `manifests/*.manifest.json` + `runtime_inventory.json`.
- **Scaling & ABI extension point**:
  - `AMDatabase` (`AM_DIMENSIONS = 24`) fixes the 24-dim row layout and hard filters (`clip`, `category`, `ball`, `action`). New owned clips or Arena FC packs (#384) add rows via `am_add` / `mm_add_trajectory` or append rows to schema-v2 JSON tables without breaking the C ABI or v3 `.gfmotion` cache for `in_place` clips.
  - Current brute-force `am_search` is O(N) over candidate rows (`~0.028 ms` for 30 players x 138 rows in `motion_headless`, `1707` rows in AFL). Beyond a few thousand rows per hard-filter bucket, introduce a cluster/IVF index behind `am_search_if` without changing the caller contract.
unchanged. This byte-level inventory is not a complete per-animation legal or
retargeting audit. New derivation requires separate provenance review.
