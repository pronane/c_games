# Sprite Forge Output Contract (`schema_version: 1.0.0`)

Sprite Forge (`sprite_forge/`) publishes versioned, engine-independent output
formats consumed by `Gaelic_Football_3d`, `Hurling_3d`, `aussies_rules_3d`,
`HD_Fighter`, `Arena FC`, and the shared motion manifest
(`shared/arena_motion/MANIFEST_SCHEMA.md`, #407).

## Versioning & Compatibility Rules

- **SemVer `schema_version` (`MAJOR.MINOR.PATCH`)**:
  - **PATCH (`1.0.x`)**: documentation or non-functional clarifications.
  - **MINOR (`1.x.0`)**: additive optional fields, new enum values with safe
    defaults, or new clip names. Existing readers must continue to work.
  - **MAJOR (`x.0.0`)**: breaking field renames, removed keys, coordinate
    convention changes, or changed event semantics. Requires a migration note
    here and simultaneous updates to `sprite_forge/schemas/` and consumers.

## Schemas (`sprite_forge/schemas/`)

| Output File | Schema | Consumers |
| --- | --- | --- |
| `game_packs/<pack>.json` | `game_pack.schema.json` | Studio Games tab, `shared/arena_motion/manifest.py` (#407) |
| `game_character.json` | `game_character.schema.json` | Godot / Unity / Unreal / raylib / web loaders |
| `atlas.json` | `atlas.schema.json` | 2D sprite & kit sheet loaders |
| `anim/manifest.json` | `anim_manifest.schema.json` | Separate GLB/FBX animation library (#557, `sforge/animexport.py`) |
| `asset_budgets.json` | `asset_budgets.json` | GLB size, VRAM texture memory, and triangle budgets (#557) |

## Self-Containment (#413, #414)

- `sprite_forge/` has no mandatory runtime imports from sibling `c_games`
  folders. Cross-folder CLI glue lives behind explicit path/target flags or
  optional test fixtures, enforced by `python tools/check_self_contained.py`.
- All schemas and budgets are validated by `python tools/validate_schemas.py`
  and `python tools/check_asset_budgets.py`.
