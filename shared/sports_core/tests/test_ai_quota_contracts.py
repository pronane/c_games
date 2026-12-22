#!/usr/bin/env python3
"""#964 quota contracts: optional-output, config-null, intents-null, permutation.

These are the non-degenerate fixtures from #964 that must not regress
without evaluation. The harder hard-quota/team/ordering design is
documented in test_ai_quota_probe.py and remains unfixed until
paired seeded matches and model evaluation.
"""
import pathlib, subprocess, tempfile, textwrap, os, sys

ROOT = pathlib.Path(__file__).resolve().parents[3]
CORE = ROOT / "shared" / "sports_core"

C_PROG = r"""
#include "shared/sports_core/ai_intent.h"
#include <stdio.h>
int main(){
    AiIntentConfig cfg; ai_intent_config_default(&cfg); cfg.contestQuota=1;
    AiPlayerState players[4];
    for(int i=0;i<4;i++){ players[i].pos.x=(float)i; players[i].pos.z=0; players[i].role=AI_ROLE_RUCK; players[i].stamina01=1.0f; players[i].onField=1; }
    AiBallState ball={{0,0}, -1};
    AiIntent out[4]; int diag[AI_INTENT_COUNT]={0};
    // optional-output consistency
    AiIntent out1[4]; int diag1[AI_INTENT_COUNT]={0};
    ai_team_intents(&cfg, players,4,&ball,out1,diag1);
    int c_with = diag1[AI_INTENT_CONTEST];
    AiIntent out2[4];
    int c_null=0; { AiIntent tmp[4]; int d2[AI_INTENT_COUNT]={0}; ai_team_intents(&cfg, players,4,&ball,tmp,d2); for(int i=0;i<4;i++) if(tmp[i].kind==AI_INTENT_CONTEST) c_null++; }
    // Actually ai_team_intents with NULL diagnostics still enforces quota via localDiagnostics — count via out kind
    AiIntent out3[4]; ai_team_intents(&cfg, players,4,&ball,out3,NULL);
    int cnt_null=0; for(int i=0;i<4;i++) if(out3[i].kind==AI_INTENT_CONTEST) cnt_null++;
    int cnt_with=0; for(int i=0;i<4;i++) if(out1[i].kind==AI_INTENT_CONTEST) cnt_with++;
    printf("with=%d null=%d\n", cnt_with, cnt_null);
    if(cnt_with!=cnt_null){ fprintf(stderr,"optional-output divergence with=%d null=%d\n",cnt_with,cnt_null); return 2; }
    if(cnt_with!=1){ fprintf(stderr,"expected 1 contest for default quota1, got %d\n",cnt_with); return 3; }

    // config-null and intents-null contracts: must not crash, return onField
    AiIntent out4[4]; int diag4[AI_INTENT_COUNT]={0};
    int r1 = ai_team_intents(NULL, players,4,&ball,out4,diag4);
    if(r1!=4){ fprintf(stderr,"config-null expected 4, got %d\n",r1); return 4; }
    int diag5[AI_INTENT_COUNT]={0};
    int r2 = ai_team_intents(&cfg, players,4,&ball,NULL,diag5);
    if(r2!=4){ fprintf(stderr,"intents-null expected 4, got %d\n",r2); return 5; }
    // both null config and intents
    int r3 = ai_team_intents(NULL, players,4,&ball,NULL,NULL);
    if(r3!=4){ fprintf(stderr,"both-null expected 4, got %d\n",r3); return 6; }

    // custom weights: roleWeight=1 others 0 quota1 — currently yields 4 contests (not a hard guarantee)
    AiIntentConfig cfg2; ai_intent_config_default(&cfg2); cfg2.contestQuota=1; cfg2.roleWeight=1.0f; cfg2.spaceWeight=0; cfg2.pressureWeight=0; cfg2.fatigueWeight=0;
    AiIntent out5[4]; int diag6[AI_INTENT_COUNT]={0};
    ai_team_intents(&cfg2, players,4,&ball,out5,diag6);
    int cnt_custom=0; for(int i=0;i<4;i++) if(out5[i].kind==AI_INTENT_CONTEST) cnt_custom++;
    printf("custom quota1 contests=%d (documented non-guarantee)\n", cnt_custom);
    if(cnt_custom!=4){ fprintf(stderr,"custom expected 4 (current non-guarantee), got %d\n",cnt_custom); return 7; }

    // 6-ruck quota2 ordering: current code leaves 1 contest, not 2 — documented, not a hard guarantee
    AiPlayerState players6[6]; for(int i=0;i<6;i++){ players6[i].pos.x=0; players6[i].pos.z=0; players6[i].role=AI_ROLE_RUCK; players6[i].stamina01=1.0f; players6[i].onField=1; }
    AiIntentConfig cfg3; ai_intent_config_default(&cfg3); cfg3.contestQuota=2;
    AiIntent out6[6]; int diag7[AI_INTENT_COUNT]={0};
    ai_team_intents(&cfg3, players6,6,&ball,out6,diag7);
    int cnt6=0; for(int i=0;i<6;i++) if(out6[i].kind==AI_INTENT_CONTEST) cnt6++;
    printf("6-ruck quota2 contests=%d (documented)\n", cnt6);
    if(cnt6!=2){ fprintf(stderr,"6-ruck expected 2 (current), got %d\n",cnt6); return 8; }

    printf("quota contracts ok\n");
    return 0;
}
"""

# The issue's permutation artifact plus the learned/hybrid ("mode") contracts,
# run through ai_team_intents_ex with the shipped models.
MODE_PERM_C = r"""
#include "shared/sports_core/ai_intent.h"
#include "shared/sports_core/ai_intent_ml.h"
#include <stdio.h>
#include <string.h>

static int kinds_equal(const AiIntent *a, const AiIntent *b, int n) {
    for (int i = 0; i < n; ++i) if (a[i].kind != b[i].kind) return 0;
    return 1;
}

static int contest_count(const AiIntent *out, int n) {
    int c = 0;
    for (int i = 0; i < n; ++i) if (out[i].kind == AI_INTENT_CONTEST) c++;
    return c;
}

/* #964 permutation fixture: symmetric all-ruck six, ball centred, quota 2.
 * Documented artifact: both contest intents land in the last three array
 * entries, all on one physical side; swapping the two groups swaps which
 * physical side keeps both slots. This test PINS the artifact so any change
 * to it (the harder team/ordering design) must come with fresh evaluation. */
static int permutation_case(void) {
    const float xsA[6] = {-3,-2,-1, 1,2,3};
    const float xsB[6] = { 3, 2, 1,-1,-2,-3};
    AiIntentConfig cfg; ai_intent_config_default(&cfg); cfg.contestQuota = 2;
    AiBallState ball = {{0,0}, -1};
    int sideA = 0, sideB = 0;
    for (int order = 0; order < 2; ++order) {
        AiPlayerState p6[AI_MAX_PLAYERS];
        memset(p6, 0, sizeof p6);
        for (int i = 0; i < 6; ++i) {
            p6[i].pos.x = (order ? xsB : xsA)[i];
            p6[i].role = AI_ROLE_RUCK;
            p6[i].stamina01 = 1.0f;
            p6[i].onField = 1;
        }
        AiIntent out[AI_MAX_PLAYERS];
        int diag[AI_INTENT_COUNT] = {0};
        ai_team_intents(&cfg, p6, 6, &ball, out, diag);
        if (contest_count(out, 6) != 2) {
            fprintf(stderr, "permutation order %d: expected 2 contests, got %d\n", order, contest_count(out, 6));
            return 10;
        }
        for (int i = 0; i < 3; ++i) {
            if (out[i].kind == AI_INTENT_CONTEST) {
                fprintf(stderr, "permutation order %d: contest in first three entries (%d)\n", order, i);
                return 11;
            }
        }
        int side = 0;
        for (int i = 0; i < 6; ++i) if (out[i].kind == AI_INTENT_CONTEST) {
            int s = (p6[i].pos.x > 0) - (p6[i].pos.x < 0);
            if (side && s != side) {
                fprintf(stderr, "permutation order %d: contests split across sides\n", order);
                return 12;
            }
            side = s;
        }
        if (order) sideB = side; else sideA = side;
    }
    if (sideA == sideB) {
        fprintf(stderr, "permutation: swap did not swap the winning side (%d vs %d)\n", sideA, sideB);
        return 13;
    }
    printf("  ok permutation artifact pinned (swap flips side %d -> %d)\n", sideA, sideB);
    return 0;
}

/* Mode/diagnostic fixtures: optional-output parity and null contracts through
 * ai_team_intents_ex for the learned and hybrid modes with shipped models.
 * Counts must stay non-degenerate (>=1) so the quota path is exercised. */
static int mode_case(const char *modelPath, int modeVal, int nPlayers, int quota, const char *tag) {
    AiMlModel model;
    if (!ai_ml_load(modelPath, &model)) {
        fprintf(stderr, "%s: model load failed: %s\n", tag, modelPath);
        return 20;
    }
    AiMlMode mode = (AiMlMode)modeVal;
    AiIntentConfig cfg; ai_intent_config_default(&cfg); cfg.contestQuota = quota;
    AiBallState ball = {{0,0}, -1};
    AiPlayerState p[AI_MAX_PLAYERS];
    memset(p, 0, sizeof p);
    const float xs6[6] = {-3,-2,-1, 1,2,3};
    for (int i = 0; i < nPlayers; ++i) {
        p[i].pos.x = (nPlayers == 6) ? xs6[i] : (float)i;
        p[i].role = AI_ROLE_RUCK;
        p[i].stamina01 = 1.0f;
        p[i].onField = 1;
    }
    AiIntent with[AI_MAX_PLAYERS], without[AI_MAX_PLAYERS];
    int diag[AI_INTENT_COUNT] = {0};
    int n1 = ai_team_intents_ex(&model, mode, &cfg, p, nPlayers, &ball, with, diag);
    int n2 = ai_team_intents_ex(&model, mode, &cfg, p, nPlayers, &ball, without, NULL);
    int cw = contest_count(with, nPlayers);
    if (n1 != nPlayers || n2 != nPlayers) {
        fprintf(stderr, "%s: onField %d/%d != %d\n", tag, n1, n2, nPlayers);
        return 21;
    }
    if (cw != contest_count(without, nPlayers) || !kinds_equal(with, without, nPlayers)) {
        fprintf(stderr, "%s: optional-output divergence\n", tag);
        return 22;
    }
    if (cw < 1 || cw > quota) {
        fprintf(stderr, "%s: non-degenerate quota contract failed: contests=%d quota=%d\n", tag, cw, quota);
        return 23;
    }
    /* config-null and intents-null contracts through the ex helper */
    AiIntent o[AI_MAX_PLAYERS];
    int d[AI_INTENT_COUNT] = {0};
    if (ai_team_intents_ex(&model, mode, NULL, p, nPlayers, &ball, o, d) != nPlayers) {
        fprintf(stderr, "%s: config-null contract failed\n", tag);
        return 24;
    }
    if (ai_team_intents_ex(&model, mode, &cfg, p, nPlayers, &ball, NULL, d) != nPlayers) {
        fprintf(stderr, "%s: intents-null contract failed\n", tag);
        return 25;
    }
    if (ai_team_intents_ex(&model, mode, NULL, p, nPlayers, &ball, NULL, NULL) != nPlayers) {
        fprintf(stderr, "%s: all-null contract failed\n", tag);
        return 26;
    }
    printf("  ok %s: parity + null contracts (contests=%d <= quota=%d)\n", tag, cw, quota);
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: %s <tactical_v1.aai> <tactical_outcome_v1.aai>\n", argv[0]); return 2; }
    int rc = permutation_case();
    if (rc) return rc;
    /* hybrid + tactical_v1 exercises the quota demotion (2 contests / quota 2) */
    rc = mode_case(argv[1], AI_ML_MODE_HYBRID, 6, 2, "hybrid tactical_v1 spatial6 q2");
    if (rc) return rc;
    /* learned + outcome model contests on the ruck chain (1 contest / quota 1) */
    rc = mode_case(argv[2], AI_ML_MODE_LEARNED, 4, 1, "learned outcome_v1 ruck4 q1");
    if (rc) return rc;
    /* hybrid + outcome model on the spatial six */
    rc = mode_case(argv[2], AI_ML_MODE_HYBRID, 6, 2, "hybrid outcome_v1 spatial6 q2");
    if (rc) return rc;
    printf("mode/permutation contracts ok\n");
    return 0;
}
"""

def main():
    with tempfile.TemporaryDirectory() as tmp:
        tmp = pathlib.Path(tmp)
        src = tmp / "check.c"
        src.write_text(C_PROG)
        binp = tmp / "check"
        subprocess.run(["cc","-std=c99","-O2","-I",str(ROOT),str(src),str(ROOT/"shared/sports_core/ai_intent.c"),"-lm","-o",str(binp)], check=True)
        r = subprocess.run([str(binp)], capture_output=True, text=True)
        print(r.stdout)
        if r.returncode != 0:
            print(r.stderr, file=sys.stderr)
            sys.exit(r.returncode)
        # mode + permutation contracts (learned/hybrid helpers, shipped models)
        src2 = tmp / "mode_perm.c"
        src2.write_text(MODE_PERM_C)
        binp2 = tmp / "mode_perm"
        subprocess.run(["cc","-std=c99","-O2","-I",str(ROOT),str(src2),
                        str(ROOT/"shared/sports_core/ai_intent.c"),
                        str(ROOT/"shared/sports_core/ai_intent_ml.c"),
                        "-lm","-o",str(binp2)], check=True)
        r2 = subprocess.run([str(binp2),
                             str(CORE/"models"/"tactical_v1.aai"),
                             str(CORE/"models"/"tactical_outcome_v1.aai")],
                            capture_output=True, text=True)
        print(r2.stdout)
        if r2.returncode != 0:
            print(r2.stderr, file=sys.stderr)
            sys.exit(r2.returncode)
        print("quota contract fixtures passed")

if __name__ == "__main__":
    main()
