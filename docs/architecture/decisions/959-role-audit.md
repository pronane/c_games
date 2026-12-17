# #959 — Audit inverted tactical role mappings (#782, #948)

**Status:** Audited, no gameplay mapping change shipped.  
**Branch:** `arena/8c121a6a-c-games` from `75cd868`.

## Mapping discrepancy

`shared/gaa/gaa_common.c` (source of truth for GAA positions, both teams mirrored):

| Index | `gaa_player_role` | `gaa_formation_position` (team 0 x) | Semantic |
|---|---|---|---|
| 0 | Goalkeeper | 5 | Keeper |
| 1–3 | Full back | 18 | Defensive line |
| 4–6 | Half back | 37 | Defensive |
| 7–8 | Midfield | 65 | Middle |
| 9–11 | Half forward | 92 | Attacking |
| 12–14 | Full forward | 117 | Attacking line |

Gaelic adapter `ga_ai_legacy_role` ( `Gaelic_Football_3d/src/ai_adapter.c:26` ) currently:

| Index | Legacy AI role | Intent bias (`ai_intent.c:160-165`) |
|---|---|---|
| 0 | KEEPER | SHAPE/COVER |
| 1–3 | **FORWARD** | LEAD/MARK (attack) |
| 4–5 | RUCK | CONTEST |
| 12–14 | **BACK** | COVER/SHAPE (defence) |
| others | MID | SHORT/OUTLET/CONTEST |

→ **Full backs (defensive, x=18) are scored as FORWARDs; full forwards (attacking, x=117) as BACKs — inverted.** Half backs/forwards and midfield are not distinguished beyond MID, though GAA distinguishes half lines.

Hurling `hurling_ai_legacy_role` (`Hurling_3d/src/ai_bridge.c:23`) mirrors same inversion: 1–4 FORWARD, 11+ BACK; formation init also uses `gaa_team_formation`. Hurling scorer hook/eligibility differ (check separately).

`ai_intent.c` formation_home and roleScore both consume the role, so inversion affects target placement (FORWARD `+0.35D`, BACK `-0.35D`) and utility (LEAD vs COVER).

## Why not auto-fix

Temporary Gaelic-only experiment on `d5a7402f` swapping 1–3 ↔ 12–14 to BACK/FORWARD (keeping 4–5 RUCK, rest MID):

- Core tests **pass**, but pinned `ai_match_ab` **fails** (rule/learned/hybrid) — same guard pattern as #948.
- 20×180s rule ownership-probe: free awards `151→204`, total score `45/0→66/1`,
  `mean(nearest-neighbour means)` `8.493→7.562m` — shifts are not visual-quality proof but block blind shipping.

Learned models (`tactical_outcome_v1.aai`, `tactical_v1.aai`) were trained on the existing
feature encoding (`AiRole` one-hot in `ai_intent_ml.c:23-27`). Swapping roles changes
feature distributions and would invalidate models; retraining/requalification required.
Fallback remains rule mode (deterministic, no model).

## Verification performed

- **Positional mapping:** parsed `gaa_common.c` vs `ga_ai_legacy_role` / `hurling_ai_legacy_role`; both teams mirrored (team 0 fx vs team 1 `LENGTH-fx`).
- **Semantic tests:** `shared/sports_core/tests/test_role_mapping.py` — checks GAA role names, formation x ordering (0 < 1–3 < 4–6 < 7–8 < 9–11 < 12–14), inverted mapping detection, Hurling parity, both-team mirroring, and role→intent bias (FORWARD prefers LEAD, BACK prefers COVER).
- **Paired seeds:** reuse 20-seed probe (above) — no new golden, no metrics gate relaxed.
- **Model impact:** noted; no retraining triggered.

## Next steps (tracked separately)

- Full positional mapping including half lines/midfield semantics for each sport, both teams.
- Mirrored semantic/score-feature tests with non-degenerate fixtures and rule/learned/hybrid coverage (this audit adds initial coverage).
- Model retraining / requalification decision after paired spacing/scoring/free-award + 3v3 + human footage review (#948, #698).
- Coordinate with #948 ownership fixes to avoid combined unreviewable change.

No gameplay fix or golden change in this PR.
