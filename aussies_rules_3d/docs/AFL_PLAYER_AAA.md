# AAA Player Models — Aussie Rules 3D (`#691`)

> **Update, 23 Dec 2026:** `afl_player.glb` is now built by `tools/build_sforge_players.py` from the five
> Sprite Forge footballers in `sprite_forge/library_owned/src/meshy/hero/gaelic/`. It keeps the 52 joints and
> 49 clips. The rest of this page describes the older model and is kept as history.

## Overview
`public/assets/afl_player.glb` replaces the painted-skin, flat-shaded MakeHuman fallback at runtime (`src/main.ts` prefers `./assets/afl_player.glb` and preserves `./assets/gaelic_player.glb` as fallback and contract baseline).

## Provenance & Licensing
- **Skeleton, 49 animation clips & base body topology**: Derived from `aussies_rules_3d/public/assets/gaelic_player.glb` (52-joint MakeHuman CC0 rig + 17 `LicenseRef-Owned-Meshy` Aussie Rules clips + 32 core clips) and `Gaelic_Football_3d/assets/source/makehuman_template.glb` (CC0 MakeHuman full 26,754-triangle un-culled body mesh).
- **3D Cleats & 2K/4K PBR Material Sources**: Repository-owned `LicenseRef-Owned-Meshy` assets under `sprite_forge/library_owned/src/meshy/`:
  - `props/boot/model.glb` + 2K `base_color.png`, `normal.png`, `roughness.png`, `metallic.png`
  - `textures/{jersey,shorts,socks}/` (`normal.png`, `roughness.png`, `base_color.png`)
  - `textures/skin/v0/` (2K `base_color.png`, `normal.png`, `roughness.png`)
- **Original Club Kits & Crests**: Procedural 1024×1024 canvas patterns, fictional shield crests, collars, lace-ups, and numbers in `src/render/guernsey.ts` (`guernseyAtlasTexture`). No AFL, AFLPA, club, or sponsor marks are used.

## Pipeline & Budgets
Rebuild command:
```bash
/tmp/sfvenv/bin/python aussies_rules_3d/tools/build_aaa_players.py --sport afl
```
Per-player triangle & map budgets (`v0_`..`v8_`):
- **LOD0 (`dist < 22m`)**: ~41.5k tris (`body` 21,184 curved-Loop adaptive subdivided + `jersey` sleeveless tailored guernsey 3,460 + `shorts` 3,166 + `socks` 2,280 + `boots` Meshy 3D cleats 4,542 + hair cards 2,032–3,120 + eyes/lashes/brows/scalp ~2.5k).
- **LOD1 (`22m <= dist < 48m`)**: ~24k tris simplified meshes + hair cards.
- **LOD2 (`dist >= 48m`)**: ~10k tris simplified meshes, normal maps stripped.
- **Textures**: 9 × 2048×2048 JPEG skin albedos (`skin_v0`..`skin_v8`), shared 1024px skin pore/crease normal & 512px ORM maps, 1024px Meshy kit normal/ORM/detail maps, 1024px two-tone boot albedo/normal/ORM, and 1024px coverage-balanced strand hair card atlas.

## Photogrammetry pass (sforge.photoscan v12)

The shared skin normal/ORM and all nine albedos now carry scan-grade micro-structure
(micro-plate pores, cavity AO, sebum roughness, hemoglobin mottle, lentigines), and the
guernsey/shorts/socks kit maps carry thread-level scanned weave (knit/twill/rib) in their
normal, ORM and detail channels. All deterministic, from `sforge/photoscan.py`
(gated by `sprite_forge/tools/test_photoscan.py`); rebuild with
`aussies_rules_3d/tools/build_aaa_players.py --sport afl`.
