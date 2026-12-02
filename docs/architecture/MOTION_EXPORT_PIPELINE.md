# Meshy / Sprite Forge Motion Export & Shared Corpus Pipeline (#645)

This document defines the production export, trajectory extraction, and quality-gate pipeline connecting `sprite_forge/` assets to `Gaelic_Football_3d`, `Hurling_3d`, `aussies_rules_3d`, and `shared/arena_motion/`.

## 1. End-to-End Export Path (`sprite_forge/` -> Client GLB + Manifests)

1. **Source packs & prompts**:
   - `sprite_forge/game_packs/meshy/gaelic.json` (and sibling `hurling.json`, `aussie_rules.json`, `rugby.json`) define move names, durations, loop flags, and prompts.
   - `python forge.py meshy motion --pack gaelic --mode prime --dry-run` (from `sprite_forge/`) checks credit cost before generation.
2. **Import onto shared skeleton**:
   - `python forge.py meshy import --pack gaelic` converts raw Meshy BVH files (`sprite_forge/motion_library_owned/src/meshy/.../*.bvh`) into canonical JSON clips (`sprite_forge/motion_library_owned/mz_*.json`) carrying explicit `LicenseRef-Owned-Meshy` provenance (`redistribution: "yes"`).
   - **Known mannequin limitation (#646)**: Meshy BVH `Chest` maps to `upperchest` in `sprite_forge/sforge/bonemap.py`, which the mannequin skeleton (`sprite_forge/sforge/rig.py`) currently lacks; clips with strong `Chest` counter-pitch should be visually reviewed via `GF_KICK_REVIEW=1` (`gaelic-motion-visual.yml`) and `Gaelic_Football_3d/tools/kick_lean_audit.py` before promotion.
3. **Squad look / PBR retexture & GLB bundle**:
   - `python forge.py meshy retexture --part jersey --part shorts --part skin --part boots --part gloves`
   - `python tools/gaelic_squad.py --out <out_dir>` + `python forge.py gaelic-clip merge ...` merges clips into the 52-joint squad GLB (`Gaelic_Football_3d/assets/models/gaelic_player.glb`) and updates `Gaelic_Football_3d/assets/models/meshy_clips.json` (`sha256`, `seconds`, `contact_frac`, `LicenseRef-Owned-Meshy`).
4. **Shared Arena Motion manifests (`shared/arena_motion/manifests/*.manifest.json`)**:
   - `python3 shared/arena_motion/manifest.py --write` builds `gaelic`, `hurling`, `aussie_rules`, and `rugby` manifests, extracts authentic `root_trajectory` samples in `facing_root_xz` at `t = [0.2, 0.4, 0.6]` s (strictly zeroed for `in_place` clips with `< 0.05` m planar displacement; never fabricated), and computes SHA-256 hashes.

## 2. Production Trajectory Path (`AM_DIMENSIONS = 24`)

- **Shared C99 extractor (`shared/arena_motion/arena_motion.h`)**:
  - `am_extract_root_trajectory()` and `am_build_clip_features()` classify each clip as `authored_planar` (`>= 0.05` m pelvis/root excursion) or `in_place` (`< 0.05` m), extracting `facing_root_xz` root velocity (`8..10`), `+0.2/+0.4/+0.6` s local XZ offsets (`11..16`), and unit `(sin(dyaw), cos(dyaw))` facing directions (`17..22`), plus `time_to_contact` (`23`).
  - `Gaelic_Football_3d/src/main.c` (`buildMotionDatabase()`) uses `am_build_clip_features()` + `mm_add_trajectory()` whenever a clip has `authored_planar` root displacement while keeping `in_place` locomotion clips on v3 `.gfmotion` cache parity without fabricating root displacement.

## 3. Corpus Quality & Export Alignment Gates

Run all gates locally or in CI on the exact commit SHA:

```bash
python3 shared/arena_motion/manifest.py --check
python3 shared/arena_motion/corpus_audit.py --json
python3 shared/arena_motion/tests/test_manifest.py
python3 shared/arena_motion/tests/test_corpus_audit.py
python3 shared/arena_motion/tests/test_budget_audit.py
python3 shared/arena_motion/tests/test_sprite_forge_export_alignment.py
```

These gates fail closed on:
- Missing or non-unit `root_trajectory` samples or fabricated offsets on `in_place` clips.
- Missing or out-of-bounds `contact_frac` / `seconds_until_contact`.
- Missing or non-redistributable `LicenseRef-Owned-Meshy` / SPDX provenance.
- GLB animation NaNs, non-unit quaternions, backward timestamps, or broken 52-joint rig bindings (`gaelic_player.glb`, `hurler_squad.glb`, `aussies_rules_3d/public/assets/gaelic_player.glb`).
- Exceeded LOD / triangle / file-size / texture budgets (`shared/arena_motion/budget_targets.json`).
- SHA-256 or clip-name drift between `sprite_forge/motion_library_owned/`, `Gaelic_Football_3d/assets/models/meshy_clips.json`, `gaelic_player.glb`, and `shared/arena_motion/manifests/gaelic.manifest.json`.
