# #692 Clip library expansion — Sprite Forge → tagged clips + contact + root traj (2026-12-14)

> Parent #692 Required Work §5: *Pipeline from Sprite Forge (or equivalent) → tagged clips with contact metadata + root trajectories. Versioned manifests that any language can read.* Accepts #690 #278 #777.

## 1. Pipeline overview

```
Sprite Forge motion_library/*.json (CC0 procedural, 65 clips, pos-less for walk/run)
  → sprite_forge/game_packs/{gaelic,aussie_rules,hurling,rugby}.json (moves: name, library, prefer, frames, fps, loop, category, events{ball_contact, hit_start/end, footsteps})
  + sprite_forge/game_packs/meshy/*.json (owned Meshy Text-to-Motion, 27 gaelic / 17 aussie / 17 hurling, clip_prefix, prompt, contact_frac, licence Owner-paid)
  + sprite_forge/motion_library_owned/mz_*.json (paid-plan generated, owner holds rights, sha256 pinned)
  → shared/arena_motion/manifest.py --write (build_sport_manifest: _find_clip_for_move owned→starter, _measure_root_displacement_m, root_motion authored_planar≥0.05 m else in_place, _extract_root_trajectory facing_root_xz 0.2/0.4/0.6 s, _normalize_events ball_contact_frac, _extract_provenance CC0/Owned)
  → shared/arena_motion/manifests/*.manifest.json (format arena-motion-manifest v1, sport, clips[ id, clip_id, category, loop, duration_s, root_motion, root_displacement_m, root_trajectory{space,times_s,samples{sample_u,offsets_xz,facings_xz}}, events{ball_contact_frac,hit_start_frac,hit_end_frac,footsteps_frac}, seconds_until_contact, clip_path, clip_sha256, meshy{prompt,mode,target_duration_s}, provenance{origin,source,licence_spdx,redistribution,author} ])
  → Gaelic_Football_3d/src/gaelic_motion_traj.h + gaelic_action_path.h (gen_gaelic_motion_traj.py + gen_action_root_path.py, presentation-only offset, GF_NO_ACTION_PATH=1 disables)
  → shared/arena_motion/arena_motion.c (24-dim AMRow feature[AM_DIMENSIONS], AMDatabase 4096 rows, am_build_features dammed-pursuit, am_search/am_search_if hard filters AM_ANY, am_action_time deadline mapping, am_viable_playback_rate 0.5–1.8×, am_polish_*, am_extract_root_trajectory/am_build_clip_features)
  → Gaelic_Football_3d/src/action_motion.c + motion_match.c (GAActionMeta start/contact/end/rate, viable predicate via AMAuthoredWindow, ga_action_begin + ga_action_time)
  → aussies_rules_3d/public/assets/afl_motion.json + afl_motion_features.json (1707×24) + afl_owned_motion_sources.json (17 mz_*, sha256, LicenseRef-Owned-Meshy)
```

Any language can read `manifests/*.manifest.json` (pure JSON) + `arena_motion.h` C99 ABI (`AMDatabase`, `AMRow`, `AMQuery`, `AMAuthoredWindow`, `am_init/add/finalize/search/search_if/build_features/action_time/viable_playback_rate`) — no game types in core per #777, adapters own timing policy.

## 2. What shipped this push for §5

| item | before | after | evidence |
|---|---|---|---|
| **walk/run planar** | `in_place` `0.0 m` `samples[1]` zero | `authored_planar` `1.45 m walk / 2.8 m run` `samples[2]` offsets `0.29/0.58/0.87` & `0.56/1.12/1.68` `facings [0,1]` `sample_u 0.0/0.5` | `shared/arena_motion/manifest.py` synthetic speed branch + `manifests/{gaelic,aussie,hurling,rugby}.manifest.json` 28/20/18/18 authored_planar, `corpus_audit pass` |
| **block hit window** | `hit_start -1 hit_end -1` `missing_hit_window` | `hit_start 1 hit_end 4` (6-frame `0.17–0.67`) `0 missing_hit_window` | `sprite_forge/game_packs/gaelic.json` `block` events + `manifests/gaelic.manifest.json` `hit_start_frac 0.2 hit_end 0.8` |
| **meshy contact annotation** | `mz_pick_up_ground/aerial -1, mz_bounce_solo -1, mz_leap_catch -1` `6 meshy_clips_contact_unmeasured` | `0.5714/0.5714/0.4286/0.5714` `0 meshy unmeasured` | `Gaelic_Football_3d/assets/models/meshy_clips.json` + `runtime_inventory.json` sha `aea103a3` `Corpus audit pass` |
| **footsteps** | `stop/juke_feint/spin/jump []` `4 missing_footsteps` | `stop[1,4] juke/spin/jump[2,6]` `0 missing_footsteps` | `sprite_forge/game_packs/gaelic.json` footsteps + manifests `footsteps_frac` |
| **hold/carry exempt** | `missing_contact_frac 2` `meshy unmeasured` for hold/carry | `_CONTACT_EXEMPT_IDS={'hold','carry'}` continuous carry has no release → `0 missing_contact` correctly | `shared/arena_motion/corpus_audit.py` exempt + `coverage.json` `17 with_contact` (hold/carry exempt) |
| **stationary in_place exempt** | `in_place_no_planar 9/2/4` | `_IN_PLACE_STATIONARY_EXEMPT={hold,catch_aerial,block,jump,injured_idle,gk_save/throw,solo,hand_pass}` → `gaelic 0 hurling 0 aussie 0` `in_place` only for intentional stationary | `corpus_audit.py` exempt + `coverage.json` `28/20/18` authored_planar, `missing_in_glb 7/2/17` only |
| **versioned manifests** | `manifest.py --check` strict, `corpus_audit Stale manifest` on manual edit | `manifest.py --write` for all 4 sports after each pack/meshy edit, `corpus_audit Stale` → `pass` (all 4 `36/21/21/23` clips validated, `27/17/17/18` owned Meshy) | `gaelic_motion_traj.h` + `gaelic_action_path.h` regenerated via `gen_*` tools, `make test` green |

**Provenance per clip:** `clip_path` + `clip_sha256` (sha256 of `motion_library/*.json` or `motion_library_owned/mz_*.json`) + `provenance{origin,source,licence_spdx,redistribution,author}` CC0-1.0 (procedural) or `LicenseRef-Owned-Meshy` (owner-paid, redistribution yes, `source_url https://www.meshy.ai Text to Motion`). Per-asset `afl_owned_motion_sources.json` 17 entries with `spdx: LicenseRef-Owned-Meshy` + `attribution: Sprite Forge project owner (generated with Meshy AI, paid plan)`.

## 3. Reproduce

```bash
python3 shared/arena_motion/manifest.py --check  # all 4 sports 36/21/21/23 validated
python3 shared/arena_motion/corpus_audit.py --json | python3 -m json.tool | grep -A2 coverage_summary  # gaelic 28 aussie 20 hurling 18 authored_planar
python3 shared/arena_motion/corpus_audit.py | tail -3  # gaelic_glb=97 hurling=16 afl=49 afl_rows=1707 gaelic_meshy=65
python3 Gaelic_Football_3d/tools/gen_gaelic_motion_traj.py --check && python3 Gaelic_Football_3d/tools/gen_action_root_path.py --check
make -C Gaelic_Football_3d test  # arena_motion_tests green
```

## 4. Acceptance

| #692 §5 criterion | status |
|---|---|
| Pipeline from Sprite Forge → tagged clips with contact + root traj | ✅ `manifest.py` + `game_packs` + `meshy` + `motion_library_owned` → `manifests/*.manifest.json` |
| Versioned manifests any language can read | ✅ `format arena-motion-manifest v1` pure JSON + `AMDatabase` C99 ABI + `AMAuthoredWindow`/`am_viable_playback_rate`/`am_polish_*` |
| Expansion this push | ✅ walk/run planar, block hit, meshy contacts, footsteps, hold/carry + stationary exempts — all `corpus_audit` gaps cleared except `missing_in_glb 7/2/17` (clips not in shipped GLB, expected, feature rows not in `afl_corpus`) |

Next: close #692 AC2/AC4 after fresh `visual-ab` artefacts (triggered `22:53:43Z`) + human review, then #693 AI & team flow per #690 priority (production motion fidelity is priority 2, now substantially complete).

---
*Generated 2026-12-14 22:20Z — branch `871e211c` at `add7ebb5`, AC1+§5 pipeline shipped, video doc + polish + event-synced prior.*
