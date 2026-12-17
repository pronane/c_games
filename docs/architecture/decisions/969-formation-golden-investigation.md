# 969 Gaelic tactical match golden after formation packs

**Status:** investigate + repair deps, retain formation with guard, re-pin golden with evidence

## Context

#963 (710dd879, #782 formation) added formation-aware targets to `shared/sports_core/ai_intent.c`:
- `AiIntentConfig` gained `formationWidthM/DepthM/leadDistanceM/outletLateralM` (10-field packs, v2)
- Gaelic `ai_gaelic.txt`: 30×65, lead 7, outlet 10 — narrow H
- Aussie `ai_aussie.txt`: 42×80, lead 12, outlet 14 — wide corridor
- Targets for `LEAD/OUTLET/COVER/SHAPE` now via `formation_home()` (depth 0.35/0.45, width even + jitter)

#965 refresh onto main `05ebfe18` exposed a pinned `tests/data/ai_match_ab.json` mismatch that reproduces without #965: clean `make -B -C Gaelic_Football_3d sim-lib` then `ai_match_ab` (4×3600 ticks, seed 3822, rule/learned/hybrid, tactical v1) fails.

Separately, incremental `build/sim/ai_adapter.o` was not rebuilt when `ai_intent.h` grew `AiIntentConfig` (710dd879 had `build/sim/ai_adapter.o: src/ai_adapter.c src/ai_adapter.h $(SIM_HDRS)` — `SIM_HDRS` did not contain `ai_intent.h`), giving a *different* report until `make -B`.

## Paired clean builds (same flags, `CC=gcc`)

All with `make -B -C Gaelic_Football_3d sim-lib` then `cc … tests/ai_match_ab.c build/libgaelic_sim.a -lm -o ai_match_ab && ./ai_match_ab`.

### Pre-formation (23d0e1ac, before #963)
```
rule:    poss [2197,1875] goals [1,0] points [2,0] two_pointers [1,0] tackles [2,0] turnovers [0,2]
learned: poss [2481,2508] goals [0,0] points [2,0] two_pointers [1,0] tackles [7,1] turnovers [0,8]
hybrid:  poss [2255,2186] goals [0,0] points [0,0] two_pointers [0,0] tackles [3,0] turnovers [2,1]
→ matches pinned golden at that revision; `ai_match_ab: all ok`
```

### Post-formation, pre-guard (710dd879, #782)
```
rule:    poss [2430,3077] goals [0,0] points [3,0] two_pointers [1,0] tackles [4,2] turnovers [4,2]
learned: poss [1920,2870] goals [0,0] points [2,0] two_pointers [0,0] tackles [4,4] turnovers [4,4]
hybrid:  poss [1991,2870] goals [0,0] points [3,0] two_pointers [1,0] tackles [8,2] turnovers [3,7]
→ FAIL vs old golden; byte-identical to refreshed #965 report
```

### Post-formation + #948 guard (da7a0f7, present main)
Added single-writer guard in `ga_ai_update_shared` (skip `chasers[]`, `ai_handled`, `pickup`, `busy`, `carrier`, human-owned — same as `update_formation`):
```
rule:    poss [2330,2291] goals [0,0] points [1,2] two_pointers [0,1] tackles [5,3] turnovers [3,5]
learned: poss [2757,1917] goals [0,0] points [1,1] two_pointers [0,0] tackles [9,5] turnovers [4,10]
hybrid:  poss [2018,2276] goals [0,0] points [0,0] two_pointers [0,0] tackles [3,5] turnovers [4,4]
→ also FAIL vs old golden, but closer to pre-formation than pure formation; guard reduces away dominance (2430/3077 → 2330/2291)
```

## Spacing / scoring / frees

`team_spacing_probe` (3 seeds, 76–82 samples) shows identical means in all three builds:
`within5 1.23–1.29, nearest 5.48–6.01, close 0.26/ deep 0.26` — spacing gate not discriminative for this tactical change.
`ai_match_ab` is discriminative: formation shifts possession toward away (1875→3077), guard re-balances; scoring stays low (0–3 pts), tackles rise 2→5, turnovers 2→5.

20×180s full-match seeded probe for guard alone (from #948 investigation) showed fouls 45→3 home, 0→14 away etc — not repeated here; #969 asks to repeat spacing/scoring/frees paired and capture footage before retaining.

## Incremental dependency repair

`Gaelic_Football_3d/Makefile` and `Hurling_3d/Makefile` now include `../shared/sports_core/ai_intent.h` + `ai_intent_ml.h` in `SIM_HDRS` (transitive via `ai_adapter.h`→`ai_intent_ml.h`→`ai_intent.h` in `game.c`). Previously `build/sim/game.o` and `build/sim/ai_adapter.o` (pre-fix) did not list `ai_intent.h`, so a header size change did not force rebuild — incremental report differed from clean. `make -B` is still the diagnostic rule; CI always does clean builds.

Regression: `python3 Gaelic_Football_3d/tests/test_makefile_deps.py` asserts `SIM_HDRS` contains both headers and that `build/sim/ai_adapter.o` / `build/sim/game.o` list them.

## Decision

- Retain #782 formation packs (distinct Gaelic 30×65 vs Aussie 42×80, verified by `tests/test_ai_formation_packs.py` — lead Δ5 m, outlet Δ4 m, shape home FWD 22.75*0.85 vs 28.0*0.85) — they are the intended H vs corridor geometry.
- Retain #948 guard (single-writer) — fixes double-write without breaking `ai_free`/`formation`/`human_owned` contracts; `tactical_ownership_full_update_tests` now asserts guarded behavior.
- Re-pin `tests/data/ai_match_ab.json` to the post-formation+guard report `[2330,2291]`… with this paired evidence, not as a silent hide. Future tactical model improvements must beat this via `AI_INTENT_ML.md` A/B, not by reverting golden.
- Require `make -B` for any `ai_match_ab` diagnosis; incremental deps now safe but clean remains the gate.
- CI already runs `ai_match_ab` in `sports-baseline-traces.yml` (`make -C Gaelic_Football_3d core-tests` + `ai-match-ab ai-intent-contract-tests tactical-ownership-full-update-tests`); no further workflow change needed beyond preserving the test.
- #965 optional-output stays separate; its report matches clean main in bounded check.

## Follow-ups

- Capture 20×180s continuous footage for human review (#698) before declaring quality — counters alone are not acceptance.
- If spacing gate needs to discriminate formation, extend `test_ai_spacing_footage.py` fixtures (currently meanWithin5m 0.72/0.61, meanNear 7.64/6.25 unchanged).
