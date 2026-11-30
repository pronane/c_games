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
unreferenced files. Hash verification, skeleton mappings, and full runtime
asset inventory remain open under #296. No runtime assets or fallbacks change.
