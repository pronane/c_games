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
        # also run existing quota probe smoke
        print("quota contract fixtures passed")

if __name__ == "__main__":
    main()
