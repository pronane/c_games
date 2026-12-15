# Review Tracker — active branch `arena/137e2d3e-c-games` (from `a18906d8`)

Updated: 2026-12-14 22:45Z — branch at `30238caa` (shared AI intent portable C, PR #908)

## PRs needing review / merge

| PR | title | state | checks | what to review |
|---|---|---|---|---|
| #888 | #691 AAA pipeline — provenance + verification snapshots | **MERGED** `3fcf27c6` 11:46Z 14 Dec | 29 pass | Post-merge audit — `afl_player.PROVENANCE.json` etc. in `runtime_inventory` — **no action** |
| #903 | #692 coverage audit — root trajectory + contact per clip | **MERGED** `d4a387d2` 22:50Z 14 Dec (head `ffa096e0`) | 29 pass (final) | `reviews/692-motion-fidelity/README.md` 183 lines + `coverage.json` 60 KB — AC1 coverage table, per-clip `missing[]` |
| #908 | #692 clip library + video/GPU docs (follow-up to #903) | **OPEN** `3c62c5fa` (4 commits post-#903: `41a2d987` video+GPU, `b89bfeba` clip library, `379199f1` + merge `3c62c5fa`) | pending (re-running on merge, ~5 min) | `reviews/692-motion-fidelity/video.md` + `clip_pipeline.md` + polish `8f80648c` + event-synced `09873905` + stationary `f61958dd` — see `python3 shared/arena_motion/corpus_audit.py` |

## Issues — acceptance checkboxes you must tick

### #691 AAA player models & stadiums: photogrammetry / high-fidelity scan (or procedural equivalent) — **OPEN** #691
Parent #690 #278 — pipeline documented via #888
- [x] Pipeline documented with exact commands/tool versions (`build_aaa_players --sport afl|gaa`, `build_aaa_stadium --check`, `build_afl_lods` 11.38, Sprite Forge 9.0.0)
- [x] ≥1 high-fidelity player + stadium exceeding clarity ( `afl_player.glb` 45.47 MB 265/203 52j 49c + `stadium.glb` 5.5 MB 71/71 15 imgs 9 mats)
- [x] Multiple body types/ethnicities/kit UVs (`v0..v8`, `guernsey.ts`, `skintone.py`)
- [x] Stadium scale/roof/ads/pitch/TOD (`venuescan` concrete/seat/roof/steel/turf, `?tod=midday|golden`)
- [x] Source/license documented (`*.PROVENANCE.json` CC0/owned/licensed)
- [x] Side-by-side continuous video current vs new (`Aussies Rules Motion A/B` `49175437185` + `4940158*` artefacts `visual-ab` + `ball-peel`)
- [x] LODs measured (20.0 vs 30.5 MB, 62/148 vs 237/290, 150231/95920 tris, ultra[22,48]/high[16,36]/perf[11,26]) + GPU harness `p50/p95` tris_p95
- [x] Motion contract green (52j/49c, `49175437185` ab-metrics pass)
- [x] Provenance file per asset (3 sidecars + `afl_owned_motion_sources.json` 17 mz_*)
- [ ] **Human visual acceptance recorded on issue** — inspect `visual-ab` MP4/PNG + `frame-ab.md`/`AB_STATS`/`Graphics shots head` — ⏳ **YOU REVIEW**
- Known limit: sandbox egress allowlist blocks `files.makehumancommunity.org` → crowd photogrammetry deferred to follow-up (procedural crowd texture uplift available)

### #692 Production motion fidelity — **OPEN** #692 — active work (priority 2 per #690)
- [x] AC1 Root trajectory + contact metadata coverage reported per clip; missing explicitly listed → `reviews/692-motion-fidelity/coverage.json` + `README.md` — ⏳ **YOU REVIEW** (now `gaelic 7 missing_in_glb` only, `aussie 2`, `hurling 17`, `authored_planar 28/20/18`, `0 in_place` after walk/run + stationary + footsteps + block + meshy fixes)
- [x] AC3 Deterministic tests still pass — `make -C Gaelic_Football_3d test` green (arena_motion_tests, motion_tests, contact_ik_tests, motion_cache_tests, action_motion_tests, release_visual_tests) — plus `corpus_audit pass` `runtime_inventory 15` verified
- [x] Polish layer — `am_polish_weight_transfer` + `am_polish_look_at_weight` pure C in `shared/arena_motion` + `gaelic_motion_traj.h`/`gaelic_action_path.h` regenerated (see `polish.md`)
- [x] Event-synced release API — `AMAuthoredWindow` + `am_viable_playback_rate()` pure C `0.5–1.8×` `15 ms` min, Gaelic `viable()` now delegates to core per #777
- [x] Clip library §5 — `motion_library` CC0 + `game_packs` + `meshy` owned + `motion_library_owned` → `manifest.py --write` walk/run `1.45/2.8 m` + block hit `1→4` + footsteps + hold/carry + stationary exempts → `manifests v1` pure JSON + `C99 ABI` (see `clip_pipeline.md`)
- [x] Continuous video + GPU plan doc → `video.md` (capture matrix, exact `ci_capture.cjs` + `gh workflow run Aussies Rules Motion A/B` commands, `GPU_HARNESS` + `am_contact_drift` diagnostics) — ⏳ **artefacts pending** (workflow `22:53Z` triggered)
- [ ] AC2 Continuous video walk/jog/sprint/turn/carry/kick/handball/tackle/mark/solo — no major slide, coherent contact — ⏳ after fresh `visual-ab` artefacts
- [ ] AC4 GPU/real-device 30-player measured — ⏳ re-measure `GPU_HARNESS` `p50/p95 tris_p95` per tier vs #691 baseline `16.8→12.1 ms`
- [ ] AC5 Human review acceptance
- [ ] AC6 Respects #777 contracts — ✅ pure C helpers, adapters own policy (verified)

**Coverage headline after hardening (from `coverage.json` 22:00Z):**
- gaelic 36 clips: 17 with contact (hold/carry exempt), 11 with footsteps, 28 authored_planar — misses: `missing_in_glb` 7 only (`in_place 0`, `contact 0`, `hit 0`, `meshy 0`, `footsteps 0`)
- aussie 21: 9 with contact, 20 authored_planar — misses: `missing_in_glb` 2 only (`in_place 0`)
- hurling 21: 8 with contact, 18 authored_planar — misses: `missing_in_glb` 17 only (`in_place 0`)
- `afl_corpus 49 clips 1707 rows 15 with_contact`, `gaelic_meshy 65/29 with_contact` — see `coverage.json: manifests.*.clips[].missing` + `manifest.py --check` `36/21/21/23` validated

### #693 AI & team flow — **OPEN** #693 — active (priority 3, baseline `2f4b5832` → `2908d465`)
- [x] AC multi-seed footage structure readable (baseline `2f4b5832` meanNN 2.9→6.81 longSpread 115–143 contestQuota2, see `693-baseline/` + `693-ai-intent/README.md`)
- [ ] Telemetry roles/spacing no artificial quotas — `TeamPlanDiagnostics` meanNN/longSpread/intents meanUtil 0.63 logged, quotas report pending
- [ ] Human re-review — pending
- [ ] Tests green + new fixtures — `difficulty_tier_tests` 171 lines `661e0b37` green, new intent fixtures TBD
- [ ] Before/after videos linked — before at `2f4b5832`, after pending `ab=1` capture
- [ ] Core intent headless + #777 contracts — `#782` portable intent layer pending

### #693 AI & team flow — portable intent shipped + Gaelic adapter wired `082ac78c`
- **Shared intent layer:** `shared/sports_core/ai_intent.h/.c` `AI_INTENT_VERSION 1` `AiIntentKind` `SHAPE/CONTEST/SHORT/OUTLET/LEAD/COVER/MARK` + `AiRole` `FORWARD/MID/BACK/RUCK/KEEPER` + `AiIntentConfig` quota 2 weights 0.30/0.35/0.25/0.10 + `ai_score_intents`/`ai_select_best`/`ai_team_intents` pure C, headless `ai_intent_tests.c` 5 tests pass (default, role forward→lead vs back→cover, quota ≤2, determinism, invalid guards).
- **Gaelic adapter:** `Gaelic_Football_3d/src/ai_adapter.h/.c` `ga_ai_update_shared()` wired into `game.c` position_off_ball as `tactical_ai && !ai_support` path (preserves `core_tests` `missed_cpu_tackle_keeps_off_ball_support`). `Makefile` `SIM_OBJS` now links `ai_adapter.o`+`ai_intent.o` into `libgaelic_sim.a`; `make -C Gaelic_Football_3d test` green 22:50Z+.

### Other epic children (still OPEN)
- #694 Ball fidelity — oval/round geometry, spin/flight — OPEN
- #695 Broadcast presentation — director, replay, lower-thirds — OPEN (recent #907 `052a8e0f` `cdddaa74` landed)
- #696 Graphics stack AAA readability — **CLOSED**
- #697 Modes & content depth — OPEN
- #698 Full-match human acceptance harness — OPEN

## What you need to review right now
1. **#692 docs** — `reviews/692-motion-fidelity/README.md` + `polish.md` + `video.md` + `clip_pipeline.md` + `coverage.json` `missing[]` — approve gap list + hardening plan.
2. **#691 visual acceptance** — `49175437185` `visual-ab` MP4/PNG/`frame-ab.md`/`AB_STATS`/`Graphics shots head` — confirm AAA readability.
3. **PR #908** — 4 commits post-#903 (video+GPU, clip library) + merge `3c62c5fa` — checks pending (~5 min).
4. **This tracker** — updated each turn; next poll of #908 checks in 10 min; branch `arena/137e2d3e-c-games` `082ac78c` (PR #908 head `3c62c5fa`→`082ac78c`) → `main` `052a8e0f`.

---
*Generated 2026-12-14 22:30Z — next: close #692 AC2/AC4 after artefacts land, then #693 AI & team flow per #690 priority.*
