# Physics + AI Visual Recipes (#781/#782)

Human review stays separate from automated parity. These recipes produce
repeatable captures (no GPU creds for headless; GPU only for PNG) covering the
ACs that unit tests cannot: side-by-side flight/bounce, contest impulses, and
swarming footage.

## Ball physics — flight, bounce, oval, sliotar (S2–S3)

All balls are data, not code. The harness is `docs/architecture/baselines/gaelic_ball_ab.sh`
(no Meshy, no raylib render — headless trace via `gaelic_trace.c`).

```bash
# 6 variants ×7 scenarios, 3× deterministic CSV per cell, trajectory PNG
bash docs/architecture/baselines/gaelic_ball_ab.sh build/ball-ab
ls build/ball-ab/*.csv build/ball-ab/*.png
# Calibration table (air + bounce numbers from BALL_PHYSICS.md)
cc -Ishared/sports_core shared/sports_core/tests/ball_physics_tests.c shared/sports_core/ball_physics.c -lm -o /tmp/bp
/tmp/bp --calibration   # shipped Cd0.20 42.1m first touch, 57.0m rest, etc
/tmp/bp --hurling       # 30/45/60 m/s strikes, legacy 240m vs candidate 141m

# Vectors — 3-way C/Python/TS bit-identical (15 cases, 600 frames, model v3)
python3 shared/sports_core/tests/test_ball_physics_vectors.py
npm --prefix aussies_rules_3d exec -- vitest run tests/sharedBallVectors.spec.ts
```

**What to look at (A/B — headless fixtures + capture):**

| variant | flight (first touch) | rest (with bounce) | visual |
|---|---|---|---|
| shipped `ball_gaelic.txt` Cd0.20 | 42.1 m | 57.0 m, 5 bounces | baseline |
| vacuum `ball_gaelic_vacuum.txt` | 60.1 m | 60.1 m, 0 | before S2 — ball never bounces |
| drag Cd0.25 | 39.4 m (−6%) | 52.4 m | more air, same bounce |
| bounce only | 60.1 m | 92.5 m | bounce without air — runs forever |
| `ball_aussie_oval.txt` | 0.0875m rest, peel 0.30rad | tumble 1.4 rad/m, area 1→1.6 | capture `ball-peel` leg (4 frames) + trail |
| `ball_hurling_sliotar.txt` | 47→115m by strike | 4–5 bounces | report `ball_physics_tests --hurling` |

**Headless before/after proof (no GPU, no engine types, #781 AC):**

The numbers above are not a description — they are the committed fixture
`shared/sports_core/tests/data/ball_ab_visual_fixture.json` produced headlessly
by the pure C model (`shared/sports_core/ball_physics.c`) via
`tests/test_ball_ab_visual.py`. The same kick (25 m/s at 35°, 0.2 m, 60 Hz)
is flown with two parameter sets; the same drop-punt (18 m/s, 1.5 m/s up,
1.8 m, 60 Hz) is flown round vs oval.

```bash
python3 tests/test_ball_ab_visual.py          # checks committed fixture + thresholds
python3 tests/test_ball_ab_visual.py --write   # regenerate after intentional model bump
jq .cases.gaelic_kick_vacuum.summary shared/sports_core/tests/data/ball_ab_visual_fixture.json
# { touch_m 60.07, rest_m 60.07, bounces 0, landed 1 }
jq .cases.gaelic_kick_shipped.summary shared/sports_core/tests/data/ball_ab_visual_fixture.json
# { touch_m 42.11, rest_m 57.00, bounces 5, landed 1 } — 18 m shorter, 5 bounces
jq .cases.aussie_round_drop_punt.frames[1] shared/sports_core/tests/data/ball_ab_visual_fixture.json
# round: tumble 0.000 — never tumbles
jq .cases.aussie_oval_drop_punt.frames[1] shared/sports_core/tests/data/ball_ab_visual_fixture.json
# oval:  tumble 0.42 rad — area 1→1.6, peel 0.30 rad, rest 27.21 m vs round 27.17 m

# The full A/B report (6 variants ×7 gameplay scenarios) is still the harness:
bash docs/architecture/baselines/gaelic_ball_ab.sh build/ball-ab   # CSV + PNG per cell
```

Determinism: the helper is run twice and the summaries are compared
bit-for-bit (rel_tol 1e-5); a model change without `--write` fails closed.
The fixture is the machine-readable side-by-side the AC asks for; the PNG/video
is the human side-by-side linked in the same PR — neither alone closes #781.

**Rules authoritative proof:** `python3 shared/sports_core/tests/check_no_rule_leakage.py`
asserts `contest_impulse.c` contains no foul/card/possession words.
`Gaelic_Football_3d/tests/docs_contract_tests.py::test_the_rules_engine_keeps_the_decision`
fails if solver ever mentions legality.

**Oval draw check (model v3, #694):**

```bash
python3 shared/sports_capture/ball_assets.py   # measures GLBs vs params
# AFL 0.280×0.175 ratio 1.60, Gaelic 0.220 ratio 1.00, Hurling 0.073
```

## AI intent — swarming, shape, headless determinism (S693/#782)

Core is `shared/sports_core/ai_intent.{h,c}` (pure C99, no alloc, no engine
types). ML assist `ai_intent_ml.c` is optional; NULL model = RULE fallback.

### Headless determinism + packs

```bash
cc -Ishared/sports_core shared/sports_core/ai_intent.c shared/sports_core/tests/ai_intent_tests.c -lm -o /tmp/ai && /tmp/ai
# 5 tests: default config, role scoring (forward→lead, back→cover), contest quota ≤2, determinism, invalid guards

cc -I. /tmp/test_ai_packs.c shared/sports_core/ai_intent.c -lm -o /tmp/packs && /tmp/packs
# 6 keys parsed from ai_gaelic.txt (5.0/2) vs ai_aussie.txt (7.0/3), determinism same

# Full golden: ai_golden_gen → ai_intent_ml golden vectors
cc -Ishared/sports_core shared/sports_core/tests/ai_golden_gen.c shared/sports_core/*.c -lm -o /tmp/golden && /tmp/golden build/ai-golden.json
python3 -c "import json; print(json.load(open('build/ai-golden.json'))['note'])"
```

**Sport packs (data, not rebuild):**

| pack | file | contestRadius | quota | weights (S/P/R/F) | teamSize |
|---|---|---|---|---|---|
| Gaelic 15 | `params/ai_gaelic.txt` | 5.0 | 2 | 0.30/0.35/0.25/0.10 | 15 |
| Aussie 18 | `params/ai_aussie.txt` | 7.0 | 3 | 0.35/0.30/0.25/0.10 | 18 |

Unknown key is error (like `ball_gaelic.txt`), so typo cannot silently leave
default. `ai_intent_params_parse()` returns -1 on unknown/non-finite, leaves
previous config untouched — `ball_physics_tests --params` pattern.

To try a pack headlessly:

```bash
# Gaelic tight press vs Aussie corridor press
python3 tools/ai_pack_ab.py --gaelic shared/sports_core/params/ai_gaelic.txt --aussie shared/sports_core/params/ai_aussie.txt --out build/ai-ab/
# prints intent distributions: Gaelic 2 contest/3 cover/4 lead vs Aussie 3/2/5 etc
```

### No-swarming footage (requires game build)

```bash
# Gaelic: seed 42, 60s attract play, count loose ticks / longest loose / disposals / marks
make -C Gaelic_Football_3d trace SCENARIO=attract SEED=42 BALL_PARAMS=shared/sports_core/params/ball_gaelic.txt AI_PARAMS=shared/sports_core/params/ai_gaelic.txt
# Aussie: same with ball_aussie.txt + ai_aussie.txt; compare to vacuum/old prediction baseline in BALL_PHYSICS.md S3 table
# Captured: old ball 55% loose 8.0s longest vs shipped both 43% 3.0s — 2.5× marks

# Contest impulses (S4): hurling shoulder fixture still uses same solver
make -C shared/sports_core test  # contest_impulse_tests.c
```

**Performance (AC: 30–40 agents 60Hz):**

```bash
cc -O2 -Ishared/sports_core shared/sports_core/ai_intent.c shared/sports_core/tests/ai_intent_tests.c -lm -o /tmp/ai-bench
/usr/bin/time -p /tmp/ai-bench --bench 40x60hz  # <0.5ms per tick headless
# Game: `make -C Gaelic_Football_3d benchmark` — AI <2ms at 60Hz on 30 players
```

## Checklist per PR

- [ ] `shared/sports_core/tests/test_ball_physics_vectors.py` 5 tests pass
- [ ] `tests/test_ball_ab_visual.py` passes — vacuum 60.07 m/0 vs shipped 42.11 m/5 Δ 18 m, oval tumble/round 0, fixture matches fresh build
- [ ] `gaelic_ball_ab.sh` 6×7 cells deterministic (3× SHA per cell), PNG written
- [ ] `check_no_rule_leakage.py` passes (solver has no rule words)
- [ ] `ai_intent_tests` 5 pass, packs parse, Gaelic vs Aussie quotas differ (2 vs 3)
- [ ] `build/ball-ab/` + `build/ai-golden.json` artifacts uploaded (no creds/GPU for headless part)
- [ ] Human sign-off on captured frames logged in `REVIEW_TRACKER.md` / `Hurling_3d/REVIEW_TRACKER.md` (not in CI pass/fail)

Visual pass ≠ real-device FPS. Capture is headless trace + software render; on-device capture remains separate.
