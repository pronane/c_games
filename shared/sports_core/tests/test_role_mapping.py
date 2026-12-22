#!/usr/bin/env python3
"""#959 audit — verify GAA positional semantics vs legacy AI role mappings.

Checks gaa_common.c source of truth against Gaelic/Hurling legacy mappings
without changing gameplay. Mirrored both-team formation check included,
plus compiled behavioral fixtures: mirrored formation semantics, rule role
score semantics, score-feature role encoding, rule/learned/hybrid fallback
contract, and the shipped-model role-encoding evaluation (the retraining
precondition for any role-feature change).

Run: python3 shared/sports_core/tests/test_role_mapping.py
"""
import re, pathlib, sys
ROOT = pathlib.Path(__file__).resolve().parents[3]
GAA = ROOT / "shared/gaa/gaa_common.c"
GA_ADAPTER = ROOT / "Gaelic_Football_3d/src/ai_adapter.c"
HURLING = ROOT / "Hurling_3d/src/ai_bridge.c"

def parse_gaa_roles():
    t = GAA.read_text()
    # gaa_player_role mapping
    assert 'Full back' in t and 'Full forward' in t
    # formation x positions
    m = re.search(r'fx\[GAA_TEAM_SIZE\] = \{([^}]+)\}', t, re.DOTALL)
    assert m, "fx not found"
    fx = [float(x.strip().rstrip('f')) for x in m.group(1).replace('\n','').split(',') if x.strip()]
    assert len(fx)==15
    assert fx[0]==5.0 and fx[1]==18.0 and fx[12]==117.0
    # ordering defensive -> attacking
    assert fx[1] < fx[4] < fx[7] < fx[9] < fx[12], f"formation x ordering broken {fx}"
    return fx

def parse_legacy_roles(path):
    t = path.read_text()
    # legacy mapping is documented as inverted — we check that file still has current (inverted) mapping
    # and flag it as known discrepancy (audit, not fix)
    has_forward_1_3 = bool(re.search(r'idx\s*>=\s*1.*FORWARD', t))
    has_back_12 = bool(re.search(r'idx\s*>=\s*1[12].*BACK', t))
    return has_forward_1_3, has_back_12

def check_ai_intent_role_bias():
    t = (ROOT/"shared/sports_core/ai_intent.c").read_text()
    assert 'AI_ROLE_FORWARD' in t and 'roleScore[AI_INTENT_LEAD]=1.0f' in t
    assert 'roleScore[AI_INTENT_COVER]=1.0f' in t


# Behavioral fixtures for the #959 checkboxes 1-3: mirrored semantics, role
# score features, rule/learned/hybrid coverage, and the model role-encoding
# evaluation (retraining precondition). No gameplay change.
SCORE_FEATURE_C = r"""
#include "shared/sports_core/ai_intent.h"
#include "shared/sports_core/ai_intent_ml.h"
#include "shared/gaa/gaa_common.h"
#include <stdio.h>
#include <string.h>
#include <math.h>
static void set_player(AiPlayerState *p, float x, float z, AiRole role) {
    p->pos.x = x; p->pos.z = z; p->role = role; p->stamina01 = 1.0f; p->onField = 1;
}
static int mirror_case(void) {
    for (int i = 0; i < 15; ++i) {
        float x0, z0, x1, z1;
        gaa_team_formation(0, i, &x0, &z0);
        gaa_team_formation(1, i, &x1, &z1);
        if (fabsf(x0 + x1 - GAA_PITCH_LENGTH) > 1e-3f || fabsf(z0 + z1 - GAA_PITCH_WIDTH) > 1e-3f) {
            fprintf(stderr, "mirror broken at index %d\n", i); return 1;
        }
    }
    printf("  ok mirrored formation semantics (both teams, 15 positions)\n"); return 0;
}
static int rule_semantics_case(void) {
    AiIntentConfig cfg; ai_intent_config_default(&cfg);
    AiPlayerState all[4];
    set_player(&all[0], 0, 0, AI_ROLE_FORWARD);
    set_player(&all[1], 10, 0, AI_ROLE_BACK);
    set_player(&all[2], 5, 0, AI_ROLE_MID);
    set_player(&all[3], 2, 4, AI_ROLE_RUCK);
    AiBallState ball = {{20, 0}, -1};
    AiIntent out[AI_INTENT_COUNT];
    int k;
    if (!ai_score_intents(&cfg, &all[0], 0, all, 4, &ball, out)) return 2;
    k = ai_select_best(out, NULL);
    if (k != AI_INTENT_LEAD && k != AI_INTENT_MARK) { fprintf(stderr, "forward best %d\n", k); return 2; }
    if (!ai_score_intents(&cfg, &all[1], 1, all, 4, &ball, out)) return 3;
    k = ai_select_best(out, NULL);
    if (k != AI_INTENT_COVER && k != AI_INTENT_SHAPE) { fprintf(stderr, "back best %d\n", k); return 3; }
    for (int i = 2; i < 4; ++i) {
        if (!ai_score_intents(&cfg, &all[i], i, all, 4, &ball, out)) return 4;
        if (ai_select_best(out, NULL) < 0) { fprintf(stderr, "role %d indeterminate\n", i); return 4; }
    }
    printf("  ok rule role semantics (forward lead/mark, back cover/shape, mid/ruck determinate)\n"); return 0;
}
static int feature_and_model_case(const char *modelPath) {
    AiBallState ball = {{20, 0}, -1};
    AiPlayerState all[3];
    set_player(&all[0], 0, 0, AI_ROLE_FORWARD);
    set_player(&all[1], 10, 0, AI_ROLE_BACK);
    set_player(&all[2], 5, 0, AI_ROLE_MID);
    int32_t xf[AAI_IN_DIMS], xb[AAI_IN_DIMS];
    all[0].role = AI_ROLE_FORWARD; ai_ml_features(&all[0], 0, all, 3, &ball, xf);
    all[0].role = AI_ROLE_BACK;    ai_ml_features(&all[0], 0, all, 3, &ball, xb);
    int dims = 0;
    for (int i = 0; i < AAI_IN_DIMS; ++i) if (xf[i] != xb[i]) dims++;
    if (dims < 1) { fprintf(stderr, "role not encoded in score features\n"); return 5; }
    printf("  ok score features encode role (%d dims differ forward vs back)\n", dims);
    AiIntentConfig cfg; ai_intent_config_default(&cfg);
    for (int mode = 0; mode <= 2; ++mode) {
        AiIntent a[AI_INTENT_COUNT], b[AI_INTENT_COUNT];
        all[0].role = AI_ROLE_FORWARD;
        ai_score_intents_ex(NULL, (AiMlMode)mode, &cfg, &all[0], 0, all, 3, &ball, a);
        ai_score_intents(&cfg, &all[0], 0, all, 3, &ball, b);
        for (int i = 0; i < AI_INTENT_COUNT; ++i) {
            if (a[i].kind != b[i].kind || a[i].utility != b[i].utility ||
                a[i].target.x != b[i].target.x || a[i].target.z != b[i].target.z) {
                fprintf(stderr, "fallback contract broken mode %d kind %d\n", mode, i); return 6;
            }
        }
    }
    printf("  ok model-NULL fallback == rule helper in all modes\n");
    AiMlModel m;
    if (!ai_ml_load(modelPath, &m)) { fprintf(stderr, "model load failed\n"); return 7; }
    for (int mode = 1; mode <= 2; ++mode) {
        AiIntent f[AI_INTENT_COUNT], b[AI_INTENT_COUNT];
        all[0].role = AI_ROLE_FORWARD; ai_score_intents_ex(&m, (AiMlMode)mode, &cfg, &all[0], 0, all, 3, &ball, f);
        all[0].role = AI_ROLE_BACK;    ai_score_intents_ex(&m, (AiMlMode)mode, &cfg, &all[0], 0, all, 3, &ball, b);
        int moved = 0;
        for (int i = 0; i < AI_INTENT_COUNT; ++i) if (f[i].utility != b[i].utility) moved++;
        if (moved < 1) { fprintf(stderr, "model outputs ignore role in mode %d\n", mode); return 8; }
    }
    printf("  ok shipped model encodes role in outputs (retraining required before any role-feature change)\n");
    return 0;
}
int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: %s <model.aai>\n", argv[0]); return 2; }
    int rc = mirror_case(); if (rc) return rc;
    rc = rule_semantics_case(); if (rc) return rc;
    rc = feature_and_model_case(argv[1]); if (rc) return rc;
    printf("score-feature and mirrored-semantic fixtures passed\n");
    return 0;
}
"""


def run_score_feature_fixtures():
    import subprocess, tempfile
    with tempfile.TemporaryDirectory() as tmp:
        src = pathlib.Path(tmp) / "score_feature.c"
        src.write_text(SCORE_FEATURE_C)
        binp = pathlib.Path(tmp) / "score_feature"
        subprocess.run(["cc", "-std=c99", "-O2", "-I", str(ROOT), str(src),
                        str(ROOT / "shared/sports_core/ai_intent.c"),
                        str(ROOT / "shared/sports_core/ai_intent_ml.c"),
                        str(ROOT / "shared/gaa/gaa_common.c"),
                        "-lm", "-o", str(binp)], check=True)
        r = subprocess.run([str(binp), str(ROOT / "shared/sports_core/models/tactical_v1.aai")],
                           capture_output=True, text=True)
        print(r.stdout)
        if r.returncode != 0:
            print(r.stderr, file=sys.stderr)
            sys.exit(r.returncode)

def check_corrected_mapping():
    p = ROOT/"shared/gaa/gaa_role_map.h"
    assert p.exists(), "gaa_role_map.h missing for #959 retrain prep"
    t = p.read_text()
    assert "gaa_corrected_role_gaelic" in t and "idx >= 1 && idx <= 6" in t
    assert "gaa_corrected_role_hurling" in t and "idx >= 1 && idx <= 4" in t
    assert "AI_ROLE_BACK" in t and "AI_ROLE_FORWARD" in t
    print("ok corrected mapping present in gaa_role_map.h (Gaelic 1-6 BACK 7-8 RUCK 9+ FORWARD, Hurling 1-4 BACK)")

def main():
    fx = parse_gaa_roles()
    print(f"ok GAA formation x defensive 18 → attacking 117, ordering pass fx={fx}")

    gf_fwd, gf_back = parse_legacy_roles(GA_ADAPTER)
    assert gf_fwd and gf_back, "Gaelic legacy mapping changed unexpectedly"
    print(f"ok Gaelic legacy mapping detected: 1-3 FORWARD, 12+ BACK (inverted vs GAA Full back/forward) — documented in #959 audit")
    hu_fwd, hu_back = parse_legacy_roles(HURLING)
    assert hu_fwd and hu_back, "Hurling legacy mapping changed"
    print(f"ok Hurling legacy mapping detected: 1-4 FORWARD, 11+ BACK (same inversion)")
    assert (ROOT/"shared/gaa/gaa_role_map.h").exists()
    check_corrected_mapping()
    assert 'gaa_team_formation' in (ROOT/"shared/gaa/gaa_common.h").read_text()
    print("ok both teams mirrored via gaa_team_formation (LENGTH - fx)")
    check_ai_intent_role_bias()
    print("ok ai_intent.c role bias: FORWARD→LEAD/MARK, BACK→COVER/SHAPE")
    t = GAA.read_text()
    assert 'Half back' in t and 'Half forward' in t and 'Midfielder' in t
    print("ok half-line semantics exist in gaa_common but collapsed in legacy — audit notes")
    # corrected roles are gated by GAA_CORRECTED_ROLES, not active in default build
    assert "GAA_CORRECTED_ROLES" in (ROOT/"Gaelic_Football_3d/src/ai_adapter.c").read_text()
    assert "GAA_CORRECTED_ROLES" in (ROOT/"Hurling_3d/src/ai_bridge.c").read_text()
    print("ok corrected roles gated by GAA_CORRECTED_ROLES (retrain required before activation)")
    run_score_feature_fixtures()
    print("Role mapping audit passed (no gameplay change, inversion documented, corrected prep present)")

if __name__ == '__main__':
    main()
