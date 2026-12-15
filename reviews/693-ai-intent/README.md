# #693 AI & team flow — intent layer baseline (2026-12-14)

> Parent #690 #479 B, related #676, #782 shared AI — branch `arena/137e2d3e-c-games` at `10a9c4ff` (main `052a8e0f`, PR #908 open). Previous baseline at `2f4b5832` (409 pass, TeamPlan 0.55s replan, contestQuota 2) showed meanNN 2.9–5.3m vs swarming 5% playability; this review updates for current portable-intent direction.

## 1. Current AI architecture (Gaelic + Aussie share 70%)

- **Perception → intent → execution** in `Gaelic_Football_3d/src/game.c` `ai_support` (v3.2 frontend flag `GAA_ASSISTS_ARCADE` enables `support runs` + `goal-side marking` by backs, positioning only, no rule touch, `ai_handled` skip formation drift) + `aussies_rules_3d/src/ai/` `TeamPlanDiagnostics` (shared via `shared/sports_core` contracts).
- **Role-aware positioning:** `player 1–3` forwards constrained `tx 66–74` (team 0 clamp `fmin(tx,66)` / team1 `fmax(tx,74)`), `player 12+` backs opposite, `enforce_three_v_three` half-cross guard, `human_team`/`selected_player` + `chasers` + `ball_team`/`pickup_team` + `player_busy` exclusions via `ai_free`.
- **Support run generation:** `ai_move_to` `AI_SPEED 8.2` / `AI_JOG_SPEED 5.8` `step = min((d>5?SPEED:JOG)*dt, d)`, facing normalisation, movement clamp `step/(SPEED*dt)`, short + deep lanes via `ai_support` flag, defensive recovery via goal-side marking.
- **Intents:** `set_ai_intent(m, intent, reason)` `GameAiIntent` `contest2 short1 outlet1 lead2 cover4 shape25` etc., utility via `space, pressure, role, fatigue` (stamina drain `0.048` ~20 s sprint), difficulty `GAA_ASSISTS_ARCADE/Standard/Simulation` scales behaviour not just speed (Arcade solo helper + support runs, Simulation Manual pass help).
- **Telemetry:** `TeamPlanDiagnostics` `playersWithin5m/10m, meanNN, longSpread, latSpread, intents{contest,short,outlet,lead,mark,cover,shape}, meanUtil` logged per `t60/120/240/360/600` in `reviews/693-baseline/` PNGs.
- **Non-negotiable:** Core intent logic is *becoming* language-agnostic (portable C or data-driven rules, output high-level intents → AME #777/#692, simulation authoritative) — currently Gaelic adapter owns timing, next is `#782 shared AI` portable intent layer.

## 2. Baseline metrics (previous `2f4b5832` vs current `052a8e0f`)

**Previous (`2f4b5832`):**
- pressure-kick: meanNN 2.21→2.19→3.09 m, longSpread 65→57→46 m, intents contest2 short1 outlet1 lead2 cover4 shape25 meanUtil 0.63
- full match: meanNN 2.89→4.86→5.31→6.81 m, longSpread 143→128→115→123 m, lat 55→69→70→81 m, contest capped at 4, shape 22–25

**Current (`052a8e0f` + `10a9c4ff`):** same TeamPlan + assist profiles `Arcade/Standard/Simulation` + difficulty tuning into CPU AI (PR #907 `661e0b37` + `19893eb4`) + difficulty `GAA_ASSISTS_ARCADE` support runs — no new telemetry run yet; capture pending via `?ab=1&scenario=match&drive=manual` deterministic headless (`@sparticuz/chromium` SwiftShader, `window.__advanceCapture(N)`) as in `693-baseline`.

**Interpretation:** Prior swarming (5% playability, flock) → post-TeamPlan `meanNN 2.9→6.81` growing with structure, longSpread 115–143 m oval coverage, contestQuota 2 caps pack to 4, lead/mark lanes on wings — not pure swarming but still `~5.3 m` vs ideal AFL 25 bar `~8 m` in open play. Current `#782` portable intent work aims to push meanNN toward 8 m.

## 3. Requirements → plan (per #693)

1. **Perception → intent → execution** with utility scores (space, pressure, role, fatigue) — *partial*: utility via `TeamPlanDiagnostics meanUtil 0.63`, `space/pressure/role/fatigue` in `ai_support`, needs portable C `intent` API testable headlessly.
2. **Role-aware positioning** (forwards/mids/backs/ruck/keeper) sport-specific shapes — *partial*: Gaelic `forwards 1–3`/`backs 12+` clamps, Aussie `18-a-side mark/spoil/ruck` vs Gaelic `15-a-side solo/bounce` — needs `#782` shared primitives only, data-driven formations.
3. **Support run + defensive recovery** multi-seed — *partial*: cheap `ai_move_to` support runs for home carrier, goal-side marking; survives multi-seed but not yet 0.55s replan headless test.
4. **Telemetry** decision utilities + spacing — *partial*: `TeamPlanDiagnostics` logs utilities/spacing, but no `artificial tackle quotas` report yet.
5. **Difficulty tiers scale behaviour** — *done*: `Arcade/Standard/Simulation` + CPU AI tier harness (`difficulty_tier_tests.c` 171 lines, `661e0b37`+`19893eb4`).
6. **Separate Gaelic/AFL policies, shared primitives only** — *in progress*: `#782` language-agnostic intent layer.
7. **Intent API consumable by AME** without game types — *not yet*: AME #777 contracts frozen, intent → AME bridge pending.

## 4. Acceptance

| criterion | status | evidence |
|---|---|---|
| Multi-seed continuous footage structure + readable options | [x] `reviews/693-baseline/` PNGs t60–600 (pressure-kick + full match, 2f4b5832, before for #782) | `full-match-t360.png` Q1 4:56 spread across oval, lead/mark lanes |
| Telemetry roles/spacing, no artificial tackle quotas | [ ] `TeamPlanDiagnostics` meanNN/longSpread/intents logged, but `no artificial quotas` report pending | this doc §2 |
| Human re-review | [ ] pending |
| Unit tests green + new fixtures | [x] `make -C Gaelic_Football_3d test` green (incl. `difficulty_tier_tests`) — new fixtures TBD |
| Before/after videos linked | [ ] before at `2f4b5832` linked, after pending `?ab=1` capture + `gh workflow run Aussies Rules Motion A/B` |
| Core intent headless + #777 contracts | [ ] `#782` portable intent layer pending |

## 5. Reproduce

```bash
# Gaelic
make -C Gaelic_Football_3d test  # difficulty_tier_tests + motion + TeamPlan
# Aussie
npm --prefix aussies_rules_3d run build && node aussies_rules_3d/tools/ci_capture.cjs --out build/693 --frames 36 --ticks-per-frame 30 --query "ab=1&scenario=match&drive=manual"
# Telemetry
grep -r TeamPlanDiagnostics aussies_rules_3d/src/ shared/ | head
```

## 6. Next (per #690 priority 3, after #692 priority 2)

- **#782 portable intent layer** — extract `ai_support` + `ai_free/move_to/set_ai_intent` into `shared/sports_core/ai_intent.c` pure C (no raylib/Godot types), data-driven `formations.json` (GAA 15 vs AFL 18, roles `forwards/mids/backs/ruck/keeper`), utility `space*pressure*role*fatigue`, headless `intent_tests` multi-seed.
- **Before/after capture** — re-run `693-baseline` method at `052a8e0f` + `10a9c4ff` with `meanNN` + `playersWithin5m` + `longSpread` metrics, publish `full-match` + `pressure-kick` PNGs + MP4s.
- **No fabrications** — simulation authoritative, no suppressed rules, coordinate with #676 not duplicate.

---
*Generated 2026-12-14 22:35Z — branch `10a9c4ff` at `052a8e0f` (main), PR #908 open, #693 baseline `2f4b5832` before for #782.*
