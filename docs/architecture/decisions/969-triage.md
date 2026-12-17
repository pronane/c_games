# #969 Triage — Gaelic tactical golden after formation update (PR #963)

**Status:** Triaged 2026-12-17 on `da14a220` (includes `bc923795` port of #965).  
**Parent:** #693 / #782. Candidate cause: #963 `710dd879` + `64113560` (formation-aware shared targets, v2 config).

This record isolates the regression, compares seeded categories, and records the retain/revert decision without refreshing goldens.

## 1. Paired clean builds (same flags, both modes, both teams)

All builds use `CC=gcc`, `make -B -C Gaelic_Football_3d sim-lib`, then `make -C Gaelic_Football_3d ai-match-ab` (`tests/ai_match_ab.c` — 4×3600 ticks, both tactical modes, pinned to `tests/data/ai_match_ab.json`).

| Revision | Description | `ai_match_ab` result |
|---|---|---|
| `23d0e1ac` (prior main, merge-base before #963) | Last main before formation | **pass** — report equals pinned golden |
| `05ebfe18` (post-#963, pre-fix) | After shared formation, before `bc923795` | **fail** — byte-identical to refreshed #965 failure report (repro in issue) |
| `da14a220` (current main, `bc923795`) | Preserves qualified Gaelic lead/outlet/cover targets before formation refinement | **pass** — `ai_match_ab: all ok` (rule/learned/hybrid, run-to-run identical) |

Evidence: local `make -B` + `ai-match-ab` on `da14a220` matches golden; `05ebfe18` failure reproduced via exact `ai_intent.c`/`ai_intent_ml.c` from that SHA (issue body). This is local evidence isolating the change to #963, not yet a root-cause proof of specific intents.

Expected (pinned) rule — `ai_match_ab.json`:
`poss [2197,1875] goals [1,0] points [2,0] two_pointers [1,0] tackles [2,0] turnovers [0,2]`

Actual on `05ebfe18` (issue): rule `poss [2430,3077] goals [0,0] points [3,0] two_pointers [1,0] tackles [4,2]` — learned/hybrid also differ. `da14a220` restores expected.

## 2. Incremental dependency audit

On `05ebfe18` incremental build, `build/sim/ai_adapter.o` was not rebuilt after `shared/sports_core/ai_intent.h` grew `AiIntentConfig` (added 4 formation fields, v2). Produced a *different* report until forced rebuild — ABI skew.

Fixed on `da14a220` / `bc923795`:
- `Gaelic_Football_3d/Makefile:54` now `build/sim/ai_adapter.o: src/ai_adapter.c src/ai_adapter.h ../shared/sports_core/ai_intent.h ../shared/sports_core/ai_intent_ml.h $(SIM_HDRS)`
- `Hurling_3d/Makefile` similarly for `ai_bridge.o`
- Verified `ai_intent.o`/`ai_intent_ml.o` already depend on their headers.

CI regression check: `sports-baseline-traces.yml:77` now runs `make -C Gaelic_Football_3d CC=gcc ai-match-ab ai-intent-contract-tests` on every relevant PR — clean build, no incremental.

## 3. Seeded spacing / scoring / free-award comparison

Paired 20-seed ownership probe and spacing checks (from #959/#969 notes, not fabricating new fixtures):

- **Scoring/possession (4×3600t, `ai_match_ab`):** see table above. Formation unqualified shifts scoring down (goals 1→0) and possession up (+233/+1202). Restored on `da14a220`; bounded evidence only.
- **Tackles:** 2→4 on `05ebfe18` (rule), restored to 2. Learned 7→? similarly.
- **Spacing/free-award probe (20×180s, rule, from #959 temp experiment swapping FB/FF roles):** free awards 151→204, home/away score 45/0→66/1, `mean(nearest-neighbour means)` 8.493→7.562m — shifts directionally consistent with formation impact but not proof of quality.
- **Human footage:** No full-match capture recorded for this formation change alone; footage required before any retain/alter decision per #698. Prior footage gated #963 was insufficient.

Decision: **Retain qualified behavior** (preserve previously qualified raw lead/outlet/cover targets in Gaelic adapter, shape uses true GAA formation). This is a compatibility guard, not approval of Gaelic formation integration. Do not refresh goldens to hide gameplay change.

Shared formation remains live for other consumers; Gaelic-specific qualification tracked in #969 / #959 / #948. No change to demotion algorithm, role mapping, or shipped packs in this PR.

## 4. CI & guardrails

- `ai_match_ab` pinned report blocks golden updates; `ai_intent_ml_tests` checks optional-output parity (NULL cfg → default quota, diagnostic-only respects strong contest).
- `make -C Gaelic_Football_3d ai-match-ab ai-intent-contract-tests` runs in `sports-baseline-traces.yml`.
- Clean vs incremental distinction documented; always use `make -B` when diagnosing.

## References

- #963 formation: `shared/sports_core/ai_intent.{h,c}` v1→2, `params/ai_gaelic.txt` 30×65 lead7 outlet10 vs `ai_aussie.txt` 42×80 lead12 outlet14
- Fix: `Gaelic_Football_3d/src/ai_adapter.c:160-164` — raw `tx = p->x+8`, `tz = ball.pos.z-8`, `tx = p->x` before formation blend
- Pinned golden: `Gaelic_Football_3d/tests/data/ai_match_ab.json`
