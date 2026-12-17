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

**Sport packs (data, not rebuild — now formation-aware, v2):**

| pack | file | contestRadius | quota | weights (S/P/R/F) | formation (W×D) | lead | outlet | teamSize |
|---|---|---|---|---|---|---|---|
| Gaelic 15 | `params/ai_gaelic.txt` | 5.0 | 2 | 0.30/0.35/0.25/0.10 | 30×65 m narrow H | 7 m | 10 m | 15 |
| Aussie 18 | `params/ai_aussie.txt` | 7.0 | 3 | 0.35/0.30/0.25/0.10 | 42×80 m wide corridor | 12 m | 14 m | 18 |

Formation geometry lives in the pack, not the solver: `formationWidthM`,
`formationDepthM`, `leadDistanceM`, `outletLateralM` (AI_INTENT_VERSION 2).
`ai_intent.c` reads them for `lead`/`outlet` targets and `shape` home
(`forward +0.35D, back -0.35D, keeper -0.45D, spread W across squad`). Headless
proof:

```bash
python3 tests/test_ai_formation_packs.py
# Gaelic narrow 30x65 lead7 outlet10 vs Aussie wide 42x80 lead12 outlet14
# lead target G [7.0,0.0] vs A [12.0,0.0] Δ5.0 m
# shape home FWD G 19.3 vs A 23.8, BACK G -19.3 vs A -23.8
```

Unknown key is error (like `ball_gaelic.txt`), so typo cannot silently leave
default. `ai_intent_params_parse()` returns -1 on unknown/non-finite, leaves
previous config untouched — `ball_physics_tests --params` pattern.

To try a pack headlessly:

```bash
# Gaelic tight press vs Aussie corridor press
python3 tools/ai_pack_ab.py --gaelic shared/sports_core/params/ai_gaelic.txt --aussie shared/sports_core/params/ai_aussie.txt --out build/ai-ab/
# prints intent distributions: Gaelic 2 contest/3 cover/4 lead vs Aussie 3/2/5 etc
python3 tests/test_ai_formation_packs.py  # formation-aware gate: lead/outlet/shape homes differ
```

### No-swarming — continuous 60 s passage (headless telemetry + game footage)

**Headless continuous proof (no GPU, #782 AC):**

The AC asks for "continuous full-match footage shows reduced swarming and
purposeful shape" — the headless half is a 60 s @60 Hz passage (3600 ticks)
where the ball sweeps -28..+28 m with a turnover at 30 s and the *same*
squad is asked for intents every tick. Telemetry is sampled 10 Hz for charting;
summaries are full 60 Hz.

```bash
python3 tests/test_ai_spacing_footage.py          # checks fixture + thresholds
python3 tests/test_ai_spacing_footage.py --write   # regenerate after pack change
jq .cases.gaelic_15.summary shared/sports_core/tests/data/ai_spacing_fixture.json
# { meanWithin5m 0.72, maxWithin5m 2, meanNearest 7.64 m, maxContest 1/2, swarm 0.00s, shapeCover min 5 }
jq .cases.aussie_18.summary shared/sports_core/tests/data/ai_spacing_fixture.json
# { meanWithin5m 0.61, maxWithin5m 2, meanNearest 6.25 m, maxContest 1/3, swarm 0.00s, shapeCover min 6 }
jq .cases.gaelic_15.telemetry[0] shared/sports_core/tests/data/ai_spacing_fixture.json
# [tick, meanNearest, within5m, withinContestRadius, contest, shapeCover]
```

What it proves over the whole passage (not just one tick):

| metric | Gaelic 15 (quota 2, 5 m) | Aussie 18 (quota 3, 7 m) | swarm baseline (no quota) | threshold |
|---|---|---|---|---|
| mean `playersWithin5m` | 0.72 | 0.61 | >6 | <3.5 |
| max `playersWithin5m` | 2 | 2 | 12+ | <6 (Gaelic) / <7 (Aussie) |
| `meanNearestNeighbour` | 7.64 m | 6.25 m | <2.0 m | >3.0 / >2.8 m |
| max `contest` | 1/2 | 1/3 | 15/18 | ≤ quota |
| min `shape+cover` | 5 | 6 | 0 | ≥2 |
| max swarm streak (≥6 within 5 m) | 0.00 s | 0.00 s | >3 s | <0.50 s |

Fixture `shared/sports_core/tests/data/ai_spacing_fixture.json` stores the
sampled telemetry + summaries so a drift (new pack, scoring change) fails
closed — an intentional change must `--write` the fixture, exactly like
`ball_ab_visual_fixture.json`. Single-tick quota is still gated by
`ai_swarming_perf_tests.c` (15 quota 2 <5, 18 quota 3 <6, 0.02 ms/tick).

**Game footage (requires build — human side):**

```bash
# Gaelic: seed 42, 60s attract play, count loose ticks / longest loose / disposals / marks
make -C Gaelic_Football_3d trace SCENARIO=attract SEED=42 BALL_PARAMS=shared/sports_core/params/ball_gaelic.txt AI_PARAMS=shared/sports_core/params/ai_gaelic.txt
# Aussie: same with ball_aussie.txt + ai_aussie.txt; compare to vacuum/old prediction baseline in BALL_PHYSICS.md S3 table
# Captured: old ball 55% loose 8.0s longest vs shipped both 43% 3.0s — 2.5× marks
```

The headless fixture is the gate that blocks a swarming regression in CI;
the video is the human sign-off that the gate's numbers read as football.

**Contest impulses (S4):** hurling shoulder fixture still uses same solver

```bash
make -C shared/sports_core test  # contest_impulse_tests.c
```

**Performance (AC: 30–40 agents 60Hz):**

```bash
cc -O2 -Ishared/sports_core shared/sports_core/ai_intent.c shared/sports_core/tests/ai_intent_tests.c -lm -o /tmp/ai-bench
/usr/bin/time -p /tmp/ai-bench --bench 40x60hz  # <0.5ms per tick headless
# Game: `make -C Gaelic_Football_3d benchmark` — AI <2ms at 60Hz on 30 players
```

### Kicks, handpasses, marks and bounces — headless CSV/PNG per action

The S2 harness already produces all four AC actions headlessly (no GPU). This
makes the mapping explicit and gates it:

| AC action | harness scenario | what the headless shows | recipe |
|---|---|---|---|
| kick | `strike` — 25 m/s @35° from 0.2 m, isolated (no players) — air vs bounce separated | shipped 42.1 m/5 vs vacuum 60.1 m/0 Δ18 m, drag Cd0.20 vs 0.25, bounce runs on 57→60 m | `python3 tests/test_ball_ab_visual.py` (fixture `ball_ab_visual_fixture.json`) |
| handpass | `open-play` — 1800 ticks @60 Hz, kick@90 handpass@45 tackle@30 every 180 — gameplay | 9 releases (3 handpass + 6 kick) in 1800 ticks, deterministic 3× SHA, shipped vs vacuum both produce same strike count (handpass does not depend on ball params) | `python3 tests/test_handpass_mark_bounce_visual.py` (open-play handpass ≥2, kicks ≥2) |
| mark | `high-field` — contested catch, 180 ticks, observed when `HIGH_FIELD` caught | trace ≥100 ticks, both balls produce mark-able flight, no determinism drift | same test: high-field mark trace ≥100 lines, deterministic |
| bounce | `strike` — same kick, ground-contact knob: `bounce` 0 vs shipped 5 vs `bounce` file 2+ | vacuum 0 bounces vs bounce-only 2+ vs shipped 5, bounce does not move first touch (vacuum 60.07 vs bounce 60.07 Δ0.5) | same test: bounce vacuum vs bounce 627k vs 441k chars (bounces extend) |

All four are the same 6-variant ×7-scenario harness; the PNG shows them
together, the new test gates them separately so a handpass regression (e.g.,
inputs no longer trigger GAME_ACT_HANDPASS) or a bounce regression (restitution
typo leaves 0 bounces) fails closed.

```bash
# headless gates — all four actions, no GPU
python3 tests/test_ball_ab_visual.py              # kick flight vs bounce
python3 tests/test_handpass_mark_bounce_visual.py # handpass×3, mark trace, bounce extends, harness present

# human side — same harness, PNG/CSV per cell for video review
bash docs/architecture/baselines/gaelic_ball_ab.sh build/ball-ab
ls build/ball-ab/strike__*.csv build/ball-ab/open-play__*.csv build/ball-ab/high-field__*.csv
ls build/ball-ab/*.png build/ball-ab/*.md  # chart + table per scenario (kicks/handpasses/marks/bounces)
open build/ball-ab/ball-ab.png               # trajectory PNG shows all 6 balls on same axes
```

Why this is separate from `test_ball_ab.py`: that test gates the *candidate
choice* (drag shortens, bounce runs on, shipped is Cd0.20+bounce). This test
gates the *actions* the AC names — that the trace harness actually produces
handpasses, marks and bounces to compare. Together they close the \"side-by-side
visual comparison for kicks, handpasses, marks and bounces\" AC.

## Checklist per PR

- [ ] `shared/sports_core/tests/test_ball_physics_vectors.py` 5 tests pass
- [ ] `tests/test_ball_ab_visual.py` passes — vacuum 60.07 m/0 vs shipped 42.11 m/5 Δ 18 m, oval tumble/round 0, fixture matches fresh build
- [ ] `tests/test_handpass_mark_bounce_visual.py` passes — open-play 3 handpass +6 kick, high-field mark trace ≥100, bounce extends (627k vs 441k)
- [ ] `tests/test_ai_spacing_footage.py` passes — 60 s passage meanWithin5m 0.72/0.61 max 2, meanNearest 7.64/6.25 m, swarm 0.00s, quota enforced, fixture matches
- [ ] `gaelic_ball_ab.sh` 6×7 cells deterministic (3× SHA per cell), PNG written (covers kicks/handpasses/marks/bounces in one harness)
- [ ] `check_no_rule_leakage.py` passes (solver has no rule words)
- [ ] `ai_intent_tests` 5 pass, packs parse, Gaelic 30×65 vs Aussie 42×80 formation differ (lead 7 vs 12, outlet 10 vs 14); `ai_swarming_perf_tests` 0.02 ms/tick; `test_ai_formation_packs` shape homes differ (FWD 19.3 vs 23.8)
- [ ] `build/ball-ab/` + `build/ai-golden.json` artifacts uploaded (no creds/GPU for headless part)
- [ ] Human sign-off on captured frames logged in `REVIEW_TRACKER.md` / `Hurling_3d/REVIEW_TRACKER.md` (not in CI pass/fail)

Visual pass ≠ real-device FPS. Capture is headless trace + software render; on-device capture remains separate.
