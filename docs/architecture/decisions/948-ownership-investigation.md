# #948 — Pickup / busy / CPU-carrier movement ownership (#693)

**Status:** Investigation landed, no gameplay change shipped.  
**Branch:** `arena/8c121a6a-c-games` from `75cd868` (includes #977).

## Findings

Direct `ga_ai_update_shared` probe on main `488edfcf` (tactical=1/support=0, 3v3 off, idle 1/60s):
- Shirt 8 at (65,30) home / (75,30) away, ball (80,42)/(60,42) → adapter moves
  `(+0.098694,+0.094538)` home / `(-0.102043,+0.090912)` away even when marked
  pickup, `GAME_ACT_TACKLE`, or CPU carrier. Keeper (20/120,30) moves `+0.136667` in z, intent 7.

Full-update reproductions (same flags, `game_update_two`):
- **Pickup:** in-progress pickup on shirt 8 moves `(+0.046707,+0.128439)` home /
  `(+0.081047,+0.052683)` away; `support=1` control stays (`<1e-4`). Pickup action persists.
- **Busy tackle:** shirt 8 with `GAME_ACT_TACKLE` moves `(-0.106720,+0.085375)` home /
  `(-0.128647,-0.046120)` away.
- **Natural reach:** 20 seeds×180s rule, tactical=1/support=0, 3v3 on → 201 pickup starts,
  3 682 moved ticks / 5 216 pickup-persisted ticks (baseline). Guard (pickup+busy skip)
  → 240 starts, 0 moved / 6 234 ticks.

Per-phase instrumentation on seed-1 CPU-v-CPU (tactical=1/support=0, 3v3 on, `d5a7402f`):
- **Pickup:** natural pickup begins tick 621 (home #3) action_time 0.450; tick 622
  adapter moves `(+0.096241,+0.009056)`, formation `(0,0)`, whole-tick matches adapter.
  This is a naturally reached pickup write, not an injected state.
- **Busy:** away #8 tackle action_time 0 → adapter `(+0.065216,+0.071354)`.
- **Chaser double-write:** tick 0 away chaser #6 chase step `(-0.136667,0)` then
  adapter `(-0.128716,+0.045944)` → whole `(-0.265381,+0.045944)`, intent 9. Real tick writes chaser twice.
- **3v3 cover:** no handled cover player observed moving via adapter in seed-1 180s run (not proof of absence).

## Ownership model

`ai_free` / formation / chaser selection correctly exclude pickup (`pickup_team/player`),
busy (`player_busy` → `GAME_ACT_TACKLE` etc.), carriers (`ball_team/player`) and
human-owned shirts. `ga_ai_update_shared` is called after 3v3 cover and before
formation without those checks, and currently drives all `SHORT/OUTLET/LEAD/COVER/SHAPE/MARK`
intents it selects. Chaser logic and carrier phase run separately; total displacement
can include multiple writers.

## Experiments & why not shipped

| Guard | Core tests | `ai_match_ab` (4×3600t) | 20 seeds×180s deltas (rule) |
|---|---|---|---|
| pickup only | pass | **fail** (goals [1,0]→[0,0] tackles [2,0]→[4,0]) | — |
| busy only | pass | **fail** (points [2,0]→[0,0] tackles [2,0]→[8,0]) | — |
| pickup+busy | pass | **fail** | home 45→3 away 0→14 fouls 151→144 spacing 8.493→8.425m |
| chaser-only (`chasers` passed to adapter) | pass | **fail** | free awards 151→232 (behind 96→215, shoulder 25→6), first free tick 1550→690 |

All guards pass core/human-control but fail pinned reports; none shipped, no golden updated.
Chaser guard worsens behind-tackle frees; seed-1 first free at 690 shows early divergence
(home #9 carry at tick 30: baseline away #6 (98.265,11.019) intent 8 vs guard (98.894,9.855) intent 6;
tick 55 baseline away #6 possesses, guard ball loose).

Defender recovery previously broke on naive guard — preserve.

## Deliverables

- **Fixtures:** `tests/tactical_ownership_full_update_tests.c` — mirrored pickup/busy/CPU-carrier
  full-tick fixtures (diagnostic, asserts current adapter movement, support=1 control stays).
  Natural pickup reach within 700 ticks and chaser documentation.
- **Probe:** `tools/tactical_ownership_probe.c` (20 seeds×180s whole-tick movement, already on main) +
  this investigation's per-phase instrumented observations (temporary hooks, not shipped).
- **CI:** `sports-baseline-traces.yml` now runs `tactical-ownership-full-update-tests`.
- **No fix shipped:** bounded fix requires reachable pickup/action traces across initiation,
  broader paired seeds, free-award category + spacing comparisons, and human footage (#698).

Follow-on: isolate chaser vs adapter vs formation ownership with single-writer semantics;
retain existing gates until justified review.

References: #693 #944 #918, #695 broadcast, #948 comments 2026-12-17.
