# Review Tracker — active branch `arena/137e2d3e-c-games` (from `a18906d8`)

Updated: 2026-12-14 22:20Z — branch at `b89bfeba` (clip library pipeline) (main `add7ebb5`)

## PRs needing review / merge

| PR | title | state | checks | what to review |
|---|---|---|---|---|
| #888 | #691 AAA pipeline — provenance + verification snapshots | **MERGED** `3fcf27c6` 11:46Z | 29 pass | Post-merge audit — `afl_player.PROVENANCE.json` etc. in `runtime_inventory` — **no action** |
| #903 | #692 coverage audit — root trajectory + contact per clip | **OPEN** `0e77cdcc` | 8/14 pass (2026-12-14 20:45Z: `.NET core`, `Asset/Python contracts`, `Seeded sim`, `binary-size`, `contracts-and-self-contained`, `dotnet-core`, `godot-*`, `motion-headless`, `sim-linux/windows`, `netplay`, `node-hub`; pending: `Benchmarks`, `Gameplay recording`, `Godot captures`, `Graphics shots base/head`, `limbs`, `sim-compare`) | `reviews/692-motion-fidelity/README.md` (183 lines) + `coverage.json` (60 KB, 78 clips) — AC1 coverage table, per-clip `missing[]` lists; see `python3 shared/arena_motion/corpus_audit.py --json` |

## Issues — acceptance checkboxes you must tick

### #691 AAA player models & stadiums: photogrammetry / high-fidelity scan (or procedural equivalent) — **OPEN** #691
Parent #690 #278 — pipeline documented via #888
- [x] Pipeline documented with exact commands/tool versions (`build_aaa_players --sport afl|gaa`, `build_aaa_stadium --check`, `build_afl_lods` 11.38, Sprite Forge 9.0.0)
- [x] ≥1 high-fidelity player + stadium exceeding clarity ( `afl_player.glb` 45.47 MB 265/203 52j 49c + `stadium.glb` 5.5 MB 71/71 15 imgs 9 mats)
- [x] Multiple body types/ethnicities/kit UVs (`v0..v8`, `guernsey.ts`, `skintone.py`)
- [x] Stadium scale/roof/ads/pitch/TOD (`venuescan` concrete/seat/roof/steel/turf, `?tod=midday|golden`)
- [x] Source/license documented (`*.PROVENANCE.json` CC0/owned/licensed)
- [x] Side-by-side continuous video current vs new (`Aussies Rules Motion A/B` `49175437185` artefacts `visual-ab` + `ball-peel`)
- [x] LODs measured (20.0 vs 30.5 MB, 62/148 vs 237/290, 150231/95920 tris, ultra[22,48]/high[16,36]/perf[11,26]) + GPU harness `p50/p95` tris_p95
- [x] Motion contract green (52j/49c, `49175437185` ab-metrics pass, `49188597579` pass)
- [x] Provenance file per asset (3 sidecars + `afl_owned_motion_sources.json` 17 mz_*)
- [ ] **Human visual acceptance recorded on issue** — inspect `visual-ab` MP4/PNG + `frame-ab.md`/`AB_STATS`/`Graphics shots head` — ⏳ **YOU REVIEW**
- Known limit: sandbox egress allowlist blocks `files.makehumancommunity.org` → crowd photogrammetry deferred to follow-up (option B procedural crowd texture uplift available)

### #692 Production motion fidelity — **OPEN** #692 — active work
- [x] AC1 Root trajectory + contact metadata coverage reported per clip; missing explicitly listed → `reviews/692-motion-fidelity/` (this PR #903) — ⏳ **YOU REVIEW**
- [ ] AC2 Continuous video walk/jog/sprint/turn/carry/kick/handball/tackle/mark/solo — no major slide, coherent contact
- [ ] AC3 Deterministic tests still pass; new trajectory/contact tests added
- [ ] AC4 GPU/real-device frame-time 30-player measured
- [ ] AC5 Human review acceptance
- [ ] AC6 Respects #777 contracts (no game types in core)

**Coverage headline (from `coverage.json`):**
- gaelic 36 clips: 17 with contact (hold/carry exempt), 11 with footsteps, 28 authored_planar — misses: `missing_in_glb` 7 only (in_place 0, contact 0, hit 0, meshy 0, footsteps 0)
- aussie 21: 9 with contact, 20 authored_planar — misses: `missing_in_glb` 2 only (in_place 0)
- hurling 21: 8 with contact, 16 authored_planar — `missing_in_glb` 17 (16-clip GLB vs 21-clip manifest, expected)
- `afl_corpus 49 clips 1707 rows 15 with_contact`, `gaelic_meshy 65/29 with_contact` — see `reviews/692-motion-fidelity/coverage.json: manifests.*.clips[].missing`

**Polish layer shipped:** `am_polish_weight_transfer` + `am_polish_look_at_weight` in core (pure C), Gaelic headers regenerated, `make test` green — see `polish.md`.
**Event-synced API shipped:** `AMAuthoredWindow` + `am_viable_playback_rate()` pure C (0.5–1.8×, 15 ms min) — Gaelic `viable()` now delegates to core, proving language-agnostic query API.

**Clip library pipeline shipped:** `reviews/692-motion-fidelity/clip_pipeline.md` (Sprite Forge → tagged clips + contact + root traj, versioned manifests v1 pure JSON + C99 ABI, walk/run 28/20/18 + hold/carry+stationary exempts, meshy contacts, block hit, footsteps — corpus_audit pass).

**Continuous video + GPU doc shipped:** `reviews/692-motion-fidelity/video.md` (capture matrix, exact ci_capture.cjs + workflow commands, GPU_HARNESS + am_contact_drift diagnostics, AC2/AC4 mapping).

**Next implementation (planned, in priority order per Required Work §1–5):**
1. `walk`/`run` (and gaelic `hold/carry` where appropriate) `in_place` → `authored_planar` promotion + `footsteps_frac` fill — fixes 9+2 `in_place_no_planar` (est. 2 K rows, no GLB change, manifest-only)
2. `hold`/`carry` decision + `block` hit window `0.45–0.55` + 6 `meshy_clips_contact_unmeasured` hand-annotation from source footage
3. Caller-supplied future trajectory (AI intent/stick) hardening + graceful fallback to 8-dim when zero (Required Work §1)
4. Single C helper `am_query_entry(features, contact_time, action → entry, playback_rate 0.5–1.8×)` (§3 event-synced release)
5. Expand `test_manifest`/`test_corpus_audit` thresholds + `am_smooth`/IK polish (§4) + clip library pipeline (§5)
6. Continuous video + `am_contact_drift_sample` + GPU re-measure (§2/4 acceptance)

### Other epic children (still OPEN, not active this branch)
- #693 AI & team flow — swarming, support, defensive structure — OPEN
- #694 Ball fidelity — oval/round geometry, spin/flight — OPEN
- #695 Broadcast presentation — director, replay, lower-thirds — OPEN (recent #899 `cdddaa74` landed)
- #696 Graphics stack AAA readability — **CLOSED**
- #697 Modes & content depth — OPEN
- #698 Full-match human acceptance harness — OPEN

## What you need to review right now
1. **#692 coverage audit PR #903** — `reviews/692-motion-fidelity/README.md` tables + `coverage.json` `missing[]` — approve that the gap list is complete and the promotion plan (walk/run next) is correct.
2. **#691 visual acceptance** — open `49175437185` `visual-ab` artefacts (4 legs + MP4s + `frame-ab.md`) + `Graphics shots head` (once pending completes) — confirm AAA readability vs shipped.
3. **Tracker itself** — this file will be updated each turn; PR checks will be re-polled.

---
*Generated 2026-12-14 21:05Z — next poll of PR #903 pending checks in 20 min; branch `arena/137e2d3e-c-games` `0e77cdcc` → `main` `add7ebb5`.*
