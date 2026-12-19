# #959 retrain eval — corrected GAA roles

**Date:** 2026-12-18
**Branch:** arena/ab2f3ab3-c-games @ e67c59f (prep) → corrected runtime + retrain
**Datasets:**
- Gaelic corrected: 34917 records (50 matches, seed 3822, GAA_CORRECTED_ROLES)
- Hurling corrected: 26003 records (50 matches)
- Training: sprite_forge/tools/train_tactical_ai.py --objective outcome --data gaelic_corrected + hurling_corrected
- Result: tactical_outcome_v2_corrected.aai (1836 B, sha256 cb3434b3eab1973e8e5c6f6f6b9248ed04f7f45997f86a0f24bc5e5159366674) vs baseline ce21ba...

**Model metrics:**
- baseline held-out value mse 0.0714 (9913 records, 3 sports)
- corrected held-out value mse 0.0695 (60920 records, 2 sports, GAA roles)
- corrected single-sport Gaelic-only mse 0.0626 (34917 records)

**ai_match_ab (Gaelic, 4×3600 ticks, seed 3822, rule/learned/hybrid):**

Baseline (legacy roles + outcome v1, from tests/data/ai_match_ab.json):
- rule: poss [2330,2291] goals [0,0] points [1,2] two [0,1] tackles [5,3] turnovers [3,5]
- learned: poss [2757,1917] goals [0,0] points [1,1] two [0,0] tackles [9,5] turnovers [4,10]
- hybrid: poss [2018,2276] goals [0,0] points [0,0] two [0,0] tackles [3,5] turnovers [4,4]

Corrected (GAA_CORRECTED_ROLES + v2_corrected model, --model shared/sports_core/models/tactical_outcome_v2_corrected.aai):
- rule: poss [2330,2291] goals [0,0] points [1,2] two [0,1] tackles [5,3] turnovers [3,5] (unchanged – rule not using learned)
- learned: poss [1634,1947] goals [0,0] points [0,1] two [0,0] tackles [4,4] turnovers [4,4]
- hybrid: poss [1836,2263] goals [0,0] points [0,3] two [0,1] tackles [4,0] turnovers [1,3]

**Interpretation:** Corrected roles shift learned possession balance (less home dominance), reduce tackles, change scoring distribution. No statistical claim – small seed family (4 matches). Free-award/spacing fixtures not yet run; human footage review (#698) required before replacing v1.

**Next steps:** Run 20×180s spacing/free-award, 3v3, and human review per 959-retrain-prep.md §3-4; preserve rule fallback.
