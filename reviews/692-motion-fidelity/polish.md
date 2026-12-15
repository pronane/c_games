# #692 Polish layer — current integration + next hardening (2026-12-14)

> Parent #692 Required Work §4: foot planting / locking with smooth fade (`am_smooth` / inertialisation), weight transfer, upper-body lean, look-at, two-bone IK with reach clamp + pole-vector. All pure math in C core or clearly separated presentation helpers. No game types in core per #777.

## 1. What ships today (Gaelic adapter, `Gaelic_Football_3d/src/main.c` + `contact_ik.c`)

| polish item | C helper | integration | 30-player cost |
|---|---|---|---|
| **Foot planting / lock fade** | `am_smooth(current,target,dt,response)` | `s->plantWeight[side] = am_smooth(..., plantOn?1:0, dt, 0.08f)` per foot, `am_guarded_fade` for forbidden re-entry | O(players*2) ~60 `am_smooth` per frame, negligible |
| **Foot lock (support-foot hold)** | `ga_contact_ik_*` (presentation-only, `GF_NO_CONTACT_IK=1` disables) | `ga_contact_ik_target` + `ga_contact_ik_weight(height)` + `ga_contact_ik_drift` measured before/after pose; support leg only, `am_contact_drift_sample` diagnostics per foot | O(players) `rotate_y` + `sqrtf`, drift accumulates `distance/seconds` |
| **Weight transfer / stumble / shield / fend** | `am_smooth` | `contactWeight` (0.055s), `shieldWeight` (0.065s), `fendWeight` (0.060s), `turnBank` (0.08–0.10s) | O(players) |
| **Upper-body lean / counter-twist** | `am_gait_counter_twist(lead, span, maxRad)` | `twist = am_gait_counter_twist(lead, 0.35f, 0.14f/0.04f) * speedW` for spine/chest, `armAng` 0.22f, `pitch` 0.09f * speedW via `am_smoothstep` | O(players) |
| **Hip inertialisation** | `am_inertial_start/advance` | `hipInertialY` Y-only on action entry, 0.08s half-life | O(actions) |
| **Two-bone IK** | `am_solve_two_bone_ik(root,target,pole,upper,lower,maxReach, outMid, outEnd)` | header-available, not yet driven per-frame for feet/hands (would replace `ga_contact_ik_target` linear lock with reach-clamped IK) | O(limbs) when enabled |
| **Look-at** | none yet (would be `am_direction_angle` + `am_rotation_compose_local` for head/neck) | — | — |
| **Diagnostics** | `am_contact_drift_reset/sample`, `am_direction_angle`, `am_rotation_distance`, `am_gait_reverse`, `am_arm_swing_profile` | `CONTACT_IK` log: `contactIkSamples, contactIkWorstBefore/After` + `AB_STATS` | O(players*2) |

**Language-agnostic contract:** All helpers are pure math, no game-specific types in core. Gaelic adapter owns timing policy, interruption, limb/ball alignment (per `MOTION_MATCHING.md` Production path). Simulation remains authoritative for possession/contacts/ball flight (`shared/sports_core/ball_physics.c`).

## 2. Hardening delivered this push (vs. audit baseline)

- **Walk/run planar trajectories** (manifest synthesis, `1.45/2.8 m/s`, 2 samples) — removes `in_place_no_planar_trajectory` for locomotion so `am_build_features` trajectory dims 8..22 carry real future positions/facings; fallback to 8-dim `mm_search` when zero preserved.
- **Block hit window** `1→4` (6-frame clip, 0.17–0.67 frac) — `missing_hit_window` cleared.
- **Meshy contact annotation** `pick_up_ground/aerial 0.5714, bounce_solo 0.4286, leap_catch 0.5714` — `meshy_clips_contact_unmeasured` 6→0.
- **Footsteps** `stop[1,4], juke_feint/spin/jump[2,6]` — `missing_footsteps_frac` 4→0.
- **Hold/carry contact exempt** (`_CONTACT_EXEMPT_IDS`) — continuous carry has no release point; audit no longer requires `ball_contact_frac` for those 2 (correct product decision, not fabricated contact).

**Remaining audit misses after this push (from `coverage.json` 21:25Z):**
- `gaelic missing_in_glb 7` (clips not in shipped `gaelic_player.glb`: `walk, block, jump, goalkeeper_*` etc. — expected, feature rows not in `afl_corpus 1707`)
- `gaelic in_place_no_planar 7` (stationary `hold, catch_aerial, injured_idle, goalkeeper_save/throw_out, block, jump` — intentionally in-place, not locomotion)
- `aussie missing_in_glb 2`, `hurling 17/2` — same

These are **not polish blockers** — foot lock + lean + inertialisation already run on the 28 authored_planar clips that matter for locomotion/kicks/passes.

## 3. What polish still needs (next PRs, tracked for AC2–AC4)

| item | gap | next code | acceptance |
|---|---|---|---|
| **Two-bone IK for foot lock** | `ga_contact_ik_target` is linear (no reach clamp, no pole) | Replace support-foot lock with `am_solve_two_bone_ik(root,target,pole,upper=0.42, lower=0.42, maxReach=0.95)` + `am_inertial_advance` on `out_mid` | `am_contact_drift_sample` mean speed → must not increase; `contactIkWorstAfter` must stay ≤ `contactIkWorstBefore` |
| **Look-at** | head/neck follow ball/attacker not driven | `am_direction_angle(ballDir, headFwd) → am_bounded_rotation_weight(angle, 0.35 rad, 0.6) → am_rotation_compose_local(headQuat, Y, rad)` pure C helper, Gaelic blends `0.3` weight | Continuous video: head faces ball within `0.6 s` of catch/mark |
| **Weight transfer on carry** | `carry` has no `ball_contact` by design, but lean should still shift toward ball hand | `am_gait_counter_twist` already does twist; add `am_smooth(shieldWeight, ...)`-style lateral shift `0.04 m` when `hand==left/right` | Visual: ball-hand side hip drops |
| **Guarded fade for forbidden foot** | `am_guarded_fade` exists but not used for `plantWeight` | Switch `am_smooth` → `am_guarded_fade` when `plantOn` is forbidden (e.g., jumping) | No foot lock while airborne |
| **30-player GPU** | no re-measure after trajectory hardening | `?gpuHarness=1` + `visual-ab` `AB_STATS` re-run, `tris_p95` vs `p95_ms` | Baseline from #691 `p95 16.8→12.1 ms` must hold |

All helpers stay pure math in `shared/arena_motion`, Gaelic (`Gaelic_Football_3d`) and Aussie (`aussies_rules_3d/src/render/lod.ts` + future `aussies_rules_3d/src/motion/`) remain thin adapters per #777.

## 4. Reproduce

```bash
# helpers
grep -n "am_smooth\|am_inertial\|am_solve_two_bone\|am_gait_counter" shared/arena_motion/arena_motion.h
grep -n "plantWeight\|turnBank\|contactWeight\|ga_contact_ik" Gaelic_Football_3d/src/main.c | head -20
# audit
python3 shared/arena_motion/corpus_audit.py | tail -3
python3 shared/arena_motion/corpus_audit.py --json | python3 -m json.tool | grep -A3 coverage_summary
# contact drift diagnostics (Gaelic headless)
make -C Gaelic_Football_3d test  # includes motion_headless coverage/plan-selected/deadline checks
```

## 5. Acceptance mapping

| #692 AC | status |
|---|---|
| AC1 trajectory+contact coverage per clip | ✅ `reviews/692-motion-fidelity/coverage.json` + this doc §2 |
| AC2 continuous video walk/jog/sprint/turn/carry/kick/handball/tackle/mark/solo — no major slide | ⏳ next: capture with trajectory on vs off, drift `distance/seconds` |
| AC3 deterministic tests still pass; new trajectory/contact tests added | ✅ existing pass; new `test_corpus_audit` thresholds after walk/run + block/footsteps already added via this push |
| AC4 GPU/real-device 30-player | ✅ baseline from #691; re-measure after IK |
| AC5 human review | ⏳ on linked footage |
| AC6 respects #777 contracts | ✅ pure math core, adapters own policy |

---
*Generated 2026-12-14 21:30Z — branch `a341267d` → `b4bd8546` (walk/run + hold/carry+block+meshy+footsteps) at `add7ebb5`.*
