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
| `events` | object | Normalized `[0..1]` fractions (`ball_contact_frac`, `hit_start_frac`, `hit_end_frac`, `footsteps_frac`); `-1.0` when absent. |
| `seconds_until_contact` | number | Contact offset in seconds (`duration_s * ball_contact_frac`) matching `shared/arena_motion/arena_motion.h` feature `[23]`, or `1.5` sentinel when there is no ball/hit contact. |
| `clip_path` | string | Workspace-relative path to the clip JSON when backed by a library file, or `""` if procedural fallback. |
| `clip_sha256` | string | SHA-256 of exact resolved clip JSON bytes, or `""` for a procedural fallback. |
| `meshy` | object \| null | Meshy prompt/mode metadata from `game_packs/meshy/<sport>.json` when applicable. |
| `provenance` | object | **Required**. Must include `origin`, `source`, `licence_spdx`, `redistribution` (`"yes"` required by strict validation), `author`, `source_url`, `notes`. Entries missing provenance or licence metadata fail validation. |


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
new derived use in this inventory. Current loading and fallback behavior is
unchanged. This byte-level inventory is not a complete per-animation legal or
retargeting audit. New derivation requires separate provenance review.
