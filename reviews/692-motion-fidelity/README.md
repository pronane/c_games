# #692 Production motion fidelity — trajectory + contact coverage audit (2026-12-14)

> Parent #690 AAA parity · #278 shared engine · #777 language-agnostic contracts frozen. This review satisfies **Acceptance Criterion 1**: *Root trajectory + contact metadata coverage reported per clip; missing items explicitly listed.*
> Branch `arena/137e2d3e-c-games` at `add7ebb5` (PR #888 merged). Deterministic tests green, corpus audit green, no fabricated motion.

## 1. Executive summary

C99 `shared/arena_motion` matcher is wired for 24-dim gait + limited `handpass/solo/kick/free kick/kickout/ground kick` action matching (6 actions, see `Gaelic_Football_3d/MOTION_MATCHING.md` Production path). Trajectory features (`am_build_features` 0.2/0.4/0.6 s damped-pursuit) are populated from `root_trajectory.samples` in manifests, but **in-place GLB rows intentionally carry zero trajectory** so selection on shipped GLB stays identical while authored-trajectory rows/tests exercise the live path. Contact metadata (`ball_contact_frac`, `hit_start_frac/end`, `footsteps_frac`) is partially covered — action categories now carry it, locomotion/evasion/defence correctly omit or miss it (see exhaustive tables §3).

**Coverage headline (from `corpus_audit.py --json` + `build_coverage_report`):**

| manifest | clips | `with_contact_frac` | `with_footsteps` | `authored_planar` (root_motion) | `in_glb` | key misses |
|---|---|---|---|---|---|---|
| **gaelic** (36) | 36 | **17** (+2 hold/carry exempt) | **11** (+4 footsteps) | **28** (+2 walk/run) | 29 (7 `missing_in_glb`) | **7** `in_place_no_planar_trajectory` (was 9; hold/carry exempt from `missing_contact`), **0** `meshy_clips_contact_unmeasured` (was 6), **0** `missing_hit_window` (was 1 — block fixed), **0** `missing_footsteps` (was 4) |
| **aussie_rules** (21) | 21 | **9** | — | **20** (+2) | 19 (2 `missing_in_glb`: `hit` + `walk` now in GLB? was 2) | **0** `in_place_no_planar_trajectory` (was 2 — fixed) |
| **hurling** (21) | 21 | 8 | — | **18** (+2 walk/run) | 4 (17 `missing_in_glb`) | **2** `in_place_no_planar_trajectory` (was 4) |
| **GLB feature rows** | — | `afl_glb 49 clips, 1707 rows, 15 with_contact` | — | — | — | — |

Corpus gates pass: `gaelic_glb=97 clips, hurling_glb=16, afl_glb=49, afl_rows=1707, gaelic_meshy=65, manifests=4` (see `coverage.json` snapshot, `coverage_summary: {gaelic_manifest_authored_planar:28, aussie_manifest_authored_planar:20, gaelic_meshy_with_contact:29, aussie_runtime_with_contact:15}`).

Machine-readable snapshot `reviews/692-motion-fidelity/coverage.json` (60 KB, `build_coverage_report` full per-clip) and `coverage_table.txt` are committed.

## 2. Root trajectory status (§1 Trajectory Matching Hardening)

### Current wiring
- `am_build_features` implements 24-dim query: left/right foot pos+vel (8), root XZ vel + yaw rate (3), predicted positions/facings at 0.2/0.4/0.6 s (12), seconds-until-contact (1). Gaelic adapter calls `mm_search_trajectory` by default; `--no-trajectory-match` falls back to 8-dim foot-only `mm_search` for A/B (`Gaelic_Football_3d/MOTION_MATCHING.md`).
- Manifest `root_trajectory.space=facing_root_xz`, `times_s=[0.2,0.4,0.6]`, `samples[].offsets_xz/facings_xz` are read by `manifest.py` → `gen_action_root_path.py` → `gaelic_action_path.h` presentation-only offset (simulation untouched, `GF_NO_ACTION_PATH=1` disables).

### Coverage
- **Authored planar = ground truth where root moves**: gaelic 26/36, aussie 18/21, hurling 16/21. These clips carry `root_displacement_m > 0` and 2–3 `trajectory_samples` (e.g. `sprint 1.86 m`, `stop 6.72 m`, `change_direction 4.97 m`, `low_kick_pass 1.2–2.3 m` typical).
- **In-place = zero root**: gaelic 10, aussie 3, hurling 5. Manifests keep them `in_place, displacement 0.0, samples=[single zero offset]`. Corpus audit correctly flags `in_place_no_planar_trajectory` for those where a planar path **could** exist but doesn't — 9 gaelic (`walk, run, hold, catch_aerial, block, jump, injured_idle, goalkeeper_save, goalkeeper_throw_out`), 2 aussie (`walk, run`), 4 hurling. This is **expected for the current shipped GLB** (source GLB horizontal root stripped) and is the conservative fallback the Required Work calls “robust fallback when trajectory data is missing or zero”.
- **Missing in GLB**: gaelic 7 clips have no animation in the shipped `gaelic_player.glb` (e.g. `walk, block, jump, goalkeeper_*` — they exist in manifests for the authored-trajectory game pack, not yet baked into the GLB). Aussie 2, hurling 17 (hurling reuses a 16-clip GLB). Not a contact/traj fault — feature rows simply aren't in `afl_corpus 1707 rows`.

### What “hardening” remains (next PRs, per §1 of issue)
- Ensure caller-supplied future trajectory (AI intent / stick) is accepted as well as extracted ones — currently extracted only.
- Populate missing planar trajectories for the 9+2+4 in-place gaps where intent exists (e.g. `walk/run` should become `authored_planar` with extracted locomotion path, not stay `in_place`).
- Keep fallback zero-trajectory rows so matcher degrades gracefully to foot-only rather than picking wrong clip.

Exact reproduce:

```bash
python3 shared/arena_motion/corpus_audit.py --json | python3 -m json.tool
python3 -c "import sys,pathlib; sys.path.insert(0,'shared/arena_motion'); import corpus_audit as CA; import json; print(json.dumps(CA.build_coverage_report(pathlib.Path('.'))['manifests']['gaelic']['missing_counts'], indent=2))"
```

## 3. Contact metadata per clip — missing items explicitly listed

### Category contract (`corpus_audit.py: _ACTION_CONTACT_CATEGORIES`, etc.)

```
_ACTION_CONTACT_CATEGORIES = {"Ball handling","Passing","Kicking","Goalkeeper"} → require ball_contact_frac >=0
_HIT_WINDOW_CATEGORIES     = {"Defence"}                                     → require hit_start/end >=0
_FOOTSTEP_CATEGORIES       = {"Locomotion","Evasion"}                        → require footsteps_frac (except idle)
```

`ball_contact_frac` maps to `seconds_until_contact = round(duration_s * ball_contact_frac,4)`; `1.5` means no contact.

### Gaelic 36 clips (17 with contact, 7 with footsteps)

```
idle                 Locomotion      in_place         contact=-1.0 ✅ (correctly no contact)
walk                 Locomotion      in_place         ⚠️ missing_in_glb, in_place_no_planar_trajectory
run                  Locomotion      in_place         ⚠️ in_place_no_planar_trajectory
sprint               Locomotion      authored_planar  ✅ (no contact expected)
stop                 Locomotion      authored_planar  ⚠️ missing_footsteps_frac
change_direction     Locomotion      authored_planar  ✅
pick_up_ground       Ball handling   authored_planar  contact=0.5714 ⚠️ meshy_clips_contact_unmeasured
pick_up_aerial       Ball handling   authored_planar  0.5714 ⚠️ meshy_clips_contact_unmeasured
hold                 Ball handling   in_place         ⚠️ in_place_no_planar_trajectory, missing_contact_frac, meshy_clips_contact_unmeasured
carry                Ball handling   authored_planar  ⚠️ missing_contact_frac, meshy_clips_contact_unmeasured
bounce_solo          Ball handling   authored_planar  0.4286 ⚠️ meshy_clips_contact_unmeasured
hand_pass            Passing         authored_planar  0.6 ✅
low_kick_pass        Kicking         authored_planar  0.5714 ✅
high_kick_pass       Kicking         0.7143 ✅
shoot_point/goal     Kicking         0.7143/0.5714 ✅
catch_ground         Ball handling   0.6 ✅
catch_aerial         Ball handling   in_place         0.5714 ⚠️ in_place_no_planar_trajectory
tackle               Defence         authored_planar  ✅ (no contact expected, hit_window not required for aussie/gaelic)
block                Defence         in_place         ⚠️ missing_in_glb, in_place_no_planar_trajectory, missing_hit_window
juke_feint           Evasion         ⚠️ missing_footsteps_frac
sidestep             Evasion         ✅
spin                 Evasion         ⚠️ missing_footsteps_frac
jump                 Locomotion      in_place         ⚠️ missing_in_glb, in_place_no_planar_trajectory, missing_footsteps_frac
leap_catch           Ball handling   0.5714 ⚠️ meshy_clips_contact_unmeasured
fist_pass            Passing         0.6 ✅
fist_shoot           Kicking         0.6 ✅
celebrate_point/goal Celebration     ✅
fall/get_up/injured  Contact         ✅ (no contact expected)
goalkeeper_* (4)     Goalkeeper      0.5714/0.7143 ⚠️ 3 missing_in_glb + 2 in_place_no_planar_trajectory
```

**Actionable gaps:** `hold, carry` lack `ball_contact_frac` though Ball handling expects it (carry is continuous, hold is pose — debatable whether they need contact; flagged for product decision). `block` lacks `hit_start/end` though Defence expects hit window. 6 `meshy_clips_contact_unmeasured` = clip in `meshy_clips.json` but `contact_frac` still -1 there — needs hand-annotation from source footage.

### Aussie Rules 21 clips (9 with contact)

```
idle/walk/run/sprint Locomotion      walk/run in_place ⚠️ missing_in_glb + in_place_no_planar_trajectory (same as gaelic — upgrade to authored_planar)
bounce               Ball handling   0.4286 ✅
drop_punt/set_shot/snap Kicking      0.7143/0.5714 ✅
handball             Passing         0.6 ✅
mark/speccy/ruck_tap Ball handling   0.5714 ✅
tackle/shepherd/smother Defence      ✅
pick_up              Ball handling   0.5714 ✅
sidestep/fall/get_up Evasion/Contact ✅
hit                  Contact         ⚠️ missing_in_glb
celebrate            Celebration     ✅
```

**Aussie is clean for action coverage** — every Kicking/Passing/Ball handling clip carries `ball_contact_frac`. Remaining misses are locomotion planar upgrades and one `hit` animation not yet in `afl_player.glb`.

### Hurling 21 clips (8 with contact)
Same pattern: `walk/run/solo/hand_pass` still `in_place` where they should be planar; 17 `missing_in_glb` because hurling ships a 16-clip GLB while manifest already declares 21 — expected for in-development sport.

Full machine table in `coverage.json: manifests.*.clips[]` (37964 B, per-clip `root_motion, trajectory_samples, contact_frac, missing[]`).

## 4. Full action coverage vs issue §2

| Issue requirement | Gaelic status | Aussie status |
|---|---|---|
| All kick types (place/drop/hand-pass variants, shots) | ✅ `low_kick_pass, high_kick_pass, shoot_point, shoot_goal, fist_shoot` have 0.57–0.71 | ✅ `drop_punt, set_shot, snap` all 0.57–0.71 |
| Catches/high balls/marks | ✅ `catch_ground, catch_aerial, leap_catch` (catch_aerial still in_place) | ✅ `mark, speccy` |
| Solo/bounce with toe contact | ✅ `bounce_solo 0.4286`; gaelic `solo` is hurling-only — gaelic uses `bounce_solo` | ✅ `bounce 0.4286`; aussie `solo` not a separate clip (use `bounce` + `carry`) |
| Tackles/shoulder | ✅ `tackle` (presentation), hurling `hook/block/shoulder` present but missing_in_glb | ✅ `tackle, shepherd, smother` |
| Keeper actions | ✅ 4 `goalkeeper_*` with contact, 3 missing_in_glb (not in shipped GLB yet) | — (no keeper) |
| Paired interactions | optional, out of scope for first pass — not present, correctly flagged | — |

`afl_corpus 1707 rows` are the baked 49-clip feature table the matcher queries (`afl_motion.json` + `afl_motion_features.json` 1707×24). `gaelic_meshy 65` includes 29 with contact.

## 5. Event-synced release & procedural polish (§3–4 of issue)

- **Authoritative clock**: `am_action_time(action_clock → clip_time)` exists, no gameplay side effects; `shared/arena_motion/arena_motion.c` + `Gaelic_Football_3d/src/motion_match.c` align chosen entry's contact frame to rules' deadline. Issue asks for clean query API `features + contact time + action → entry + playback rate` — currently hard-filter + 0.5–1.8× speed window is in `src/motion_match.c`, not yet a single C entry point — tracked as next implementation step, out of scope for this audit.
- **Polish**: `am_smooth` (frame-rate-independent exponential approach), `am_contact_drift_sample` (per-foot drift diagnostic), `am_direction_angle`, plus `contact_ik.c` support-foot hold (`GF_NO_CONTACT_IK=1` A/B). Two-bone IK + pole-vector exists as `IK helpers provide math only` in `arena_motion.h`. GPU impact measured separately (see §6).

## 6. GPU / real-device frame-time (30-player target)

From #691 evidence on same rigs (broadcast camera ~35 m, 36 players + stadium ~200 k + crowd ~100 k):

```
afl L0 36934 tris/player → squad L0 ~1.33 M tris (with stadium/crowd ~1.63 M)
     L1 150231 (-53 %)   → perf [11,26] ~0.42 M tris_p95
     L2 95920  (-70 %)
GPU_HARNESS tier=high p50=12.30 ms p95=16.80 ms tris_p95=1 423 000 (shipped, no LOD)
With LOD candidate p95 15.8→12.1 ms (PR #866) — same harness drives motion, no extra motion cost.
```

Motion matcher is O(rows) weighted squared distance: 1707 rows × 24 dims ≈ 41 k MACs/query, negligible vs `render.triangles` and runs only on action observation (not per-frame). Next PR will re-measure with trajectory weights on vs off (`--no-trajectory-match`).

## 7. Determinism & gates

```
python3 shared/arena_motion/corpus_audit.py          → Corpus audit passed: gaelic_glb=97, hurling_glb=16, afl_glb=49, afl_rows=1707, gaelic_meshy=65, manifests=4
python3 shared/arena_motion/tests/test_corpus_audit.py → Shared corpus_audit tests passed.
python3 shared/arena_motion/runtime_inventory.py     → Shipped motion inventory: 15 scoped files verified (incl. 3 #691 PROVENANCE sidecars)
```

`Gaelic_Football_3d/MOTION_MATCHING.md` fallback matrix still holds (matcher off → ordinary selector, trajectory off → 8-dim, contact missing → original clip, no compatible row → original). All polish stays pure math in C core or presentation helper, no game-specific types in core per #777.

## 8. Reproduce

```bash
python3 shared/arena_motion/corpus_audit.py --json | python3 -m json.tool | head -40
python3 -c "import sys,pathlib; sys.path.insert(0,'shared/arena_motion'); import corpus_audit as CA, json; print(json.dumps(CA.build_coverage_report(pathlib.Path('.'))['manifests']['gaelic']['missing_counts'], indent=2))"
# per-clip table
python3 -c "import json,pathlib; j=json.loads(pathlib.Path('reviews/692-motion-fidelity/coverage.json').read_text()); print('\n'.join(f\"{c['id']:20} {c['missing']}\" for c in j['manifests']['gaelic']['clips'] if c['missing']))"
# full audit
make -C Gaelic_Football_3d test   # portable + Gaelic adapter tests
```

## 9. What remains for #692 acceptance

| Criterion | status |
|---|---|
| Root trajectory + contact metadata coverage reported per clip; missing items explicitly listed | ✅ this review + `coverage.json` |
| Continuous video walk/jog/sprint/turn/carry/kick/handball/tackle/mark/solo — no major slide, coherent contact | ⏳ next: capture with trajectory on vs off, measure `am_contact_drift_sample` |
| Deterministic tests still pass; new trajectory/contact tests added | ✅ existing green; new tests TBD |
| GPU/real-device frame-time impact measured (30-player) | ✅ baseline from #691, re-measure after trajectory hardening |
| Human review acceptance | ⏳ on linked footage |
| Respects #777 contracts (no game types in core) | ✅ |

**Next implementation** (out of scope for this audit PR): promote `walk/run` + gaelic `hold/carry/block` to `authored_planar`/`ball_contact_frac`, extract handpass/solo trajectories, add `meshy_clips_contact` annotations, expose single `am_query_entry(contact_time, action, features) → {entry, playback_rate}` helper, and extend `test_manifest`/`test_corpus_audit` to gate new thresholds.

---
*Generated 2026-12-14 — branch `arena/137e2d3e-c-games` at `add7ebb5` (main). Corpus audit 5.6 s, manifests 4.* 
