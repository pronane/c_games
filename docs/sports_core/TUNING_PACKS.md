# Tuning Packs — adding a fourth sport pack without touching core (#781/#782)

Like sidecars (`docs/sidecar/ADDING_FOURTH_SPORT.md`), ball + contest + AI
numbers live in data. Changing how far a kick flies, how hard a shoulder lands,
or how far a forward leads is a change to a `key = value` file, not to the
solver. The core is pure C99 under `shared/sports_core`; adapters in
`Gaelic_Football_3d/src/*`, `Hurling_3d/src/*`, `aussies_rules_3d/src/sim/*`
read the pack for their sport.

## Ball pack

Already done for Gaelic/Hurling/Aussie (+ oval/sliotar candidates). Pattern:

```bash
# physics from ball, not magic numbers — see BALL_PHYSICS.md §coefficients
python3 -c "from shared.sports_core.params import ball; print(ball.shape_gaelic())"
# file: params/ball_<sport>.txt  (key = value, # comments, unknown key = error)
# keys: gravity radius drag_linear drag_quadratic magnus … axis_ratio tumble_rate point_bounce
GF_BALL_PARAMS=params/ball_gaelic.txt ./Gaelic_Football_3d/gaelic_football  # env override, no rebuild
```

To add rugby (80 min, 15-a-side, 0.15m radius?):

1. Create `shared/sports_core/params/ball_rugby.txt` from `ball_gaelic.txt`, set
   `radius = 0.15`, `drag_*` from `sports_ball_shape_rugby()` if you add one,
   keep `SPORTS_BALL_MODEL_VERSION` (bump only on spec change).
2. `cc -Ishared/sports_core tests/ball_physics_tests.c ball_physics.c -lm -o /tmp/bp && /tmp/bp --params` must still pass — it compares file vs constructor field by field; tuning file without code fails.
3. Add case to `contracts/ball_physics_vectors.json` via `/tmp/bp --write` if you add new physics (oval did).

## Contest pack

`params/contest_gaelic.txt` (`contest_impulse.h`) — already data-driven (S4).
Add `contest_rugby.txt` with `[high_ball]`/`[shoulder]` sections; unknown key is
error, same parser.

## AI pack — now formation-aware (Gaelic 15 narrow H vs AFL 18 wide corridor)

`params/ai_gaelic.txt` (5.0/2, 0.30/0.35/0.25/0.10 + 30×65, lead 7, outlet 10) and
`params/ai_aussie.txt` (7.0/3, 0.35/0.30/0.25/0.10 + 42×80, lead 12, outlet 14)
encode *both* contest/weight *and* formation geometry. Both parse via
`ai_intent_params_parse()` (same discipline as `sports_ball_params_parse()`).
`AI_INTENT_VERSION` bumped 1→2 for the 4 formation keys.

```c
AiIntentConfig cfg; ai_intent_config_default(&cfg);
char *text = readFile("shared/sports_core/params/ai_gaelic.txt");
if (ai_intent_params_parse(&cfg, text) < 0) /* unknown key → keep defaults */;
ai_team_intents(&cfg, players, n, &ball, out, diag);
```

Unknown key is error so typo cannot leave default; file not found → defaults
are Gaelic 15-a-side (existing behaviour). Sport pack is selected by the
adapter (`Gaelic_Football_3d/src/ai_adapter.c` reads `ai_gaelic.txt`,
`Hurling_3d/src/ai_bridge.c` could read its own, `aussies_rules_3d` reads
`ai_aussie.txt` via `?raw` like `ball_aussie.txt`).

### Adding rugby

1. Copy `params/ai_gaelic.txt` → `params/ai_rugby.txt`, adjust:
   ```
   contestRadiusM = 6.0   # rugby breakdown is tighter than AFL open field
   contestQuota = 2
   spaceWeight = 0.28
   pressureWeight = 0.32
   roleWeight = 0.30      # forwards/back split matters more
   fatigueWeight = 0.10
   formationWidthM = 35.0 # rugby: mid-width, deep 70 m
   formationDepthM = 70.0
   leadDistanceM = 9.0
   outletLateralM = 12.0
   ```
2. No `ai_intent.h` change — additive keys would be error until added to
   `ai_params_apply_key()`, so bump is explicit.
3. Adapter: `ai_intent_config_default(&cfg); parse("ai_rugby.txt");` — no shared
   code change otherwise. Headless test in `reviews/781-782-audit.md` proves
   quota 2 vs 3 already differs Gaelic vs Aussie; rugby's 2 vs Aussie's 3 is same
   mechanism.
4. Verify:
   ```bash
   cc -Ishared/sports_core ai_intent.c tests/ai_intent_tests.c -lm -o /tmp/ai && /tmp/ai
   # add your pack to `test_ai_sport_packs.py` — Gaelic/Aussie/Rugby distributions differ
   ```

## Why this is safe

- **Additive keys are error until taught** — unknown key returns -1, caller keeps
  previous params. No silent fallback to default.
- **Missing file is not error** — adapter keeps `config_default()` (Gaelic 15),
  which is the shipped game. New sport opts in by shipping its file.
- **No engine types in core** — `AiIntentConfig` is 6 floats/ints; ball params are
  floats; contest params are masses/restitutions. All three parse without raylib,
  Godot, or Three.js.
- **Determinism** — `ai_score_intents` order is stable (enum tie-break), ball
  step order is spec in `ball_physics.h:1–8`, contest solve is pure math. Replay
  is inputs alone; `ball_ab.sh` proves 3× SHA per cell.

Contact `shared/sports_core` owners for a pack review before changing
`SPORTS_BALL_MODEL_VERSION` or `AI_INTENT_VERSION`.
