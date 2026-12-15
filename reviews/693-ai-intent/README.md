# #693 AI & team flow — intent layer + Gaelic adapter (2026-12-15)

> Parent #690 #479 B, related #676, #782 shared AI — branch `arena/137e2d3e-c-games` at `b749e789` (main `56e746fe`, PR #908 open). Baseline at `2f4b5832` (TeamPlan 0.55s replan, contestQuota 2) showed meanNN 2.9→6.81 m vs swarming 5 % playability; this review records the portable-intent + Gaelic adapter landing.

## 1. Current AI architecture (Gaelic + Aussie share 70 %)

- **Perception → intent → execution** in `Gaelic_Football_3d/src/game.c` `ai_support` (v3.2 frontend flag `GAA_ASSISTS_ARCADE` → `support runs` + `goal-side marking`, positioning only, no rule touch, `ai_handled` skip) + `aussies_rules_3d/src/sim/teamPlan.ts` `TeamPlanDiagnostics` (shared via `shared/sports_core` contracts).
- **Portable intent core:** `shared/sports_core/ai_intent.h/.c` `AI_INTENT_VERSION 1` `AiIntentKind` `SHAPE/CONTEST/SHORT/OUTLET/LEAD/COVER/MARK` + `AiRole` `FORWARD/MID/BACK/RUCK/KEEPER` + `AiIntentConfig` quota 2 weights `0.30/0.35/0.25/0.10` + `ai_score_intents`/`ai_select_best`/`ai_team_intents` pure C, no sport types, no alloc, deterministic. Headless `shared/sports_core/tests/ai_intent_tests.c` 5 tests pass (default config, role forward→lead vs back→cover, quota ≤2, determinism, invalid guards) — wired into `Gaelic_Football_3d/Makefile` `SIM_OBJS` and all headless harnesses (`motion_headless`, `gaelic_trace.sh`, `gaelic_ball_ab.sh`, `test_ball_ab.py`).
- **Gaelic adapter:** `Gaelic_Football_3d/src/ai_adapter.h/.c` `ga_ai_update_shared()` — language-agnostic core drives Gaelic positioning. Called from `game.c:position_off_ball` as `tactical_ai && !ai_support && !restart_pending` path (preserves `core_tests::missed_cpu_tackle_keeps_off_ball_support` and `gaa_symmetry_gate`). Uses real `p->stamina` (0..1), formation-biased targets (`gaa_team_formation` + ball drift), local 3v3 guard mirroring `game_can_cross_half`, and preserves legacy `SUPPORT_CLOSE/DEEP` when `ai_support` drove them. `make -C Gaelic_Football_3d test` green (core, fixed-step, difficulty, gaa, ball_physics, motion, `symmetry` 200 seeds).
- **Role-aware positioning:** `player 1–3` forwards clamped `tx 66–74` (team 0 `fmin(tx,66)` / team1 `fmax(tx,74)`), `player 12+` backs opposite, `enforce_three_v_three` half-cross guard, `human_team`/`selected_player` + `chasers` + `ball_team`/`pickup_team` + `player_busy` exclusions via `ai_free`.
- **Support generation:** `ai_move_to` `AI_SPEED 8.2` / `AI_JOG_SPEED 5.8` `step = min((d>5?SPEED:JOG)*dt, d)`, facing normalisation, movement clamp `step/(SPEED*dt)`. Legacy `update_support_and_marking` gives home carrier short `c+dir*2.2/14.0` + side `5.2/12.0` lanes (tactical) vs `3.0/13.0` + `7.5/11.0` (baseline) + give-and-go overlap; portable adapter blends `SHAPE` to formation home `fx + (ball-70)*0.35 + possession*7` and `LEAD/OUTLET/SHORT` toward formation width to avoid central clustering.
- **Intents:** `set_ai_intent(m, intent, reason)` `GameAiIntent` `contest/short/outlet/lead/cover/shape` utility via `space/pressure/role/fatigue` (stamina drain `0.048` ~20 s sprint), difficulty `GAA_ASSISTS_ARCADE/Standard/Simulation` scales behaviour not speed (PR #907 `661e0b37`+`19893eb4` + #909 `774c8c0a` settings screen).
- **Telemetry:** `TeamPlanDiagnostics` `playersWithin5m/10m, meanNN, longSpread, latSpread, intents{contest,short,outlet,lead,mark,cover,shape}, meanUtil` per `t60/120/240/360/600` in `reviews/693-baseline/` PNGs; Gaelic `GameSpacingTelemetry` `game_measure_spacing()` + `tools/team_spacing_probe.c` 45s CPU-v-CPU 2 Hz samples (current `b749e789` with `ai_support=1,tactical_ai=1,enforce_three_v_three=1`: seed11 within5 1.29 nearest 5.48, seed42 1.23/5.53, seed123 1.26/6.01 — all >4.5 gate, no swarming).
- **Non-negotiable:** Core intent is language-agnostic (portable C, output high-level intents → AME #777/#692, simulation authoritative) — adapter owns timing/sport data, core owns scoring.

## 2. Baseline metrics (previous `2f4b5832` vs current `56e746fe` + adapter)

**Previous (`2f4b5832`):**
- pressure-kick: meanNN 2.21→2.19→3.09 m, longSpread 65→57→46 m, intents contest2 short1 outlet1 lead2 cover4 shape25 meanUtil 0.63
- full match: meanNN 2.89→4.86→5.31→6.81 m, longSpread 143→128→115→123 m, lat 55→69→70→81 m, contest capped 4, shape 22–25

**Current (`56e746fe` + `b749e789` adapter):** same TeamPlan + assist profiles `Arcade/Standard/Simulation` + difficulty tuning + settings screen + portable intent wired (tactical-only path). `team_spacing_probe` with both flags (default match) meanNN 5.48–6.01 m, within5 1.23–1.29, close/deep ~0.26 each — retains full-oval spread, contestQuota 2, no swarming. Tactical-only path (`ai_support=0,tactical_ai=1`) uses adapter formation blend and passes `gaa_symmetry_gate` 200 seeds.

**Interpretation:** Swarming (5 % playability) → post-TeamPlan 2.9→6.81 m + longSpread 115–143 m + contestQuota 2; current portable layer preserves those gains and adds headless testability + 3v3-safe formation bias without reintroducing the experimental joint-distance regression (foul +26 % in 20-seed trial, see #693 comments 2026-12-15).

## 3. Requirements → plan (per #693)

1. **Perception → intent → execution with utility scores** — *done (Gaelic portable):* `ai_intent.h` `space/pressure/role/fatigue` utilities, `ai_team_intents` diagnostics; Aussie `TeamPlan` already does this.
2. **Role-aware positioning** — *done:* Gaelic `forwards 1–3`/`backs 12+` clamps + `ga_role_for_player` mapping to `FORWARD/BACK/MID/RUCK/KEEPER`, Aussie `18-a-side mark/spoil/ruck` vs Gaelic `15-a-side solo/bounce` via shared primitives + data-driven formations.
3. **Support run + defensive recovery multi-seed** — *done:* legacy `update_support_and_marking` + adapter formation blend survive multi-seed `11/42/123` 45s + symmetry gate 200 seeds.
4. **Telemetry** — *done:* `TeamPlanDiagnostics` + `GameSpacingTelemetry` `team_spacing_probe` logs utilities/spacing; no artificial tackle quotas (contestQuota 2 explicit).
5. **Difficulty tiers scale behaviour** — *done:* `Arcade/Standard/Simulation` + CPU tier harness `difficulty_tier_tests.c` 171 lines, `661e0b37`+`19893eb4` + settings screen `774c8c0a`.
6. **Separate Gaelic/AFL policies, shared primitives only** — *done:* `#782` portable C core (`ai_intent.c` no sport types) + thin Gaelic adapter (`ai_adapter.c`) + Aussie `teamPlan.ts` uses same intent taxonomy.
7. **Intent API consumable by AME** — *done (C side):* core outputs `AiIntent{kind,target,utility{space,pressure,role,fatigue}}` without game types; AME bridge via `action_motion`/`arena_motion` pending polish.

## 4. Acceptance

| criterion | status | evidence |
|---|---|---|
| Multi-seed continuous footage structure + readable options | [x] `reviews/693-baseline/` PNGs t60–600 (full match, 2f4b5832, before) + `team_spacing_probe` after (5.48–6.01 m) | `full-match-t360.png` Q1 4:56 spread, lead/mark lanes |
| Telemetry roles/spacing, no artificial tackle quotas | [x] `TeamPlanDiagnostics` + `GameSpacingTelemetry` meanNN/longSpread/intents meanUtil 0.63 logged, contestQuota 2 explicit | this doc §2 + `probe` logs |
| Human re-review | [ ] pending | — |
| Unit tests green + new fixtures | [x] `make -C Gaelic_Football_3d test` green (incl. `difficulty_tier_tests`, `ai_intent_tests` 5, symmetry gate 200, `gaelic_trace` 5/5 deterministic) | `ai_intent_tests.c` |
| Before/after videos linked | [ ] before at `2f4b5832` linked, after pending `?ab=1` capture + `gh workflow run Aussies Rules Motion A/B` | baseline PNGs |
| Core intent headless + #777 contracts | [x] portable `shared/sports_core/ai_intent` pure C, headless, no game types | `ai_intent.h/.c` + harnesses |

## 5. Reproduce

```bash
# Gaelic — portable intent + adapter
make -C Gaelic_Football_3d test  # core + difficulty + ai_intent + symmetry + gaelic_trace
cc -std=c99 -Ishared/sports_core shared/sports_core/tests/ai_intent_tests.c shared/sports_core/ai_intent.c -lm && ./a.out
make -C Gaelic_Football_3d team-spacing-probe && ./Gaelic_Football_3d/team_spacing_probe
bash docs/architecture/baselines/gaelic_trace.sh  # 5/5 deterministic 10 runs
# Aussie
npm --prefix aussies_rules_3d run build && node aussies_rules_3d/tools/ci_capture.cjs --out build/693 --frames 36 --ticks-per-frame 30 --query "ab=1&scenario=match&drive=manual"
# Telemetry
grep -r TeamPlanDiagnostics aussies_rules_3d/src/ shared/ | head
```

## 6. Next (per #690 priority 3, after #692 priority 2)

- **Before/after capture** — re-run `693-baseline` method at `56e746fe` + `b749e789` with `meanNN` + `playersWithin5m` + `longSpread` metrics, publish `full-match` + `pressure-kick` PNGs + MP4s for human re-review (`#693` re-review gate).
- **No fabrications** — simulation authoritative, no suppressed rules; keep 3v3 grace-period test from #693 comment 2026-12-15, coordinate with #676 not duplicate.

---
*Generated 2026-12-15 11:30Z — branch `b749e789` at `56e746fe` (main), PR #908 open, portable intent `30238caa` + adapter `082ac78c/d9c27738` + formation fix, #693 spacing gate >4.5 m still green.*
