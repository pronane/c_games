#!/usr/bin/env python3
"""#782 formation — packs encode distinct Gaelic vs AFL shape (#782 packs).

The 6-field packs (contestRadius/quota + 4 weights) already differ, but
formation geometry lives in data too: width, depth, lead push and outlet
lateral. This test proves the packs are formation-aware headlessly:

* Gaelic 15 — narrow H (30×65, lead 7, outlet 10)
* Aussie 18 — wide corridor (42×80, lead 12, outlet 14)
* Headless C checks that lead/outlet/shape targets differ by the pack.

No GPU, no engine types — just ai_intent.c + parse.

    python3 tests/test_ai_formation_packs.py
"""
import pathlib, subprocess, sys, tempfile, json

ROOT = pathlib.Path(__file__).resolve().parents[1]

C_PROG = r"""
#include "shared/sports_core/ai_intent.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *read_file(const char *p){FILE*f=fopen(p,"rb"); if(!f) return NULL; fseek(f,0,SEEK_END); long n=ftell(f); fseek(f,0,SEEK_SET); char*b=malloc(n+1); fread(b,1,n,f); b[n]=0; fclose(f); return b;}
int main(int argc,char**argv){
    const char *ga = argc>1?argv[1]:"shared/sports_core/params/ai_gaelic.txt";
    const char *au = argc>2?argv[2]:"shared/sports_core/params/ai_aussie.txt";
    char *t1=read_file(ga); char *t2=read_file(au);
    if(!t1||!t2){fprintf(stderr,"read fail\n"); return 2;}
    AiIntentConfig g,a; ai_intent_config_default(&g); ai_intent_config_default(&a);
    if(ai_intent_params_parse(&g,t1)<0||ai_intent_params_parse(&a,t2)<0){fprintf(stderr,"parse fail\n"); return 2;}
    // One forward at origin, one back at origin, ball far to see lead/outlet
    AiPlayerState fwd={{0,0}, AI_ROLE_FORWARD, 1.0f,1};
    AiPlayerState back={{0,0}, AI_ROLE_BACK, 1.0f,1};
    AiPlayerState mid={{0,0}, AI_ROLE_MID, 1.0f,1};
    AiBallState ball={{20,5}, -1};
    AiPlayerState squad[3]={fwd,mid,back};
    AiIntent outG[AI_INTENT_COUNT], outA[AI_INTENT_COUNT];
    ai_score_intents(&g, &squad[0],0, squad,3, &ball, outG);
    ai_score_intents(&a, &squad[0],0, squad,3, &ball, outA);
    AiIntent gLead = outG[AI_INTENT_LEAD], aLead = outA[AI_INTENT_LEAD];
    AiIntent gOutlet = outG[AI_INTENT_OUTLET], aOutlet = outA[AI_INTENT_OUTLET];
    AiIntent gShape, aShape;
    // shape for forward vs back uses home — check via direct home calc:
    // forward shape should be near +depth*0.35, back near -depth*0.35
    AiPlayerState fwd2={{0,0}, AI_ROLE_FORWARD,1,1};
    AiPlayerState back2={{0,0}, AI_ROLE_BACK,1,1};
    AiIntent sgF[AI_INTENT_COUNT], saF[AI_INTENT_COUNT], sgB[AI_INTENT_COUNT], saB[AI_INTENT_COUNT];
    ai_score_intents(&g,&fwd2,0,squad,3,&ball,sgF);
    ai_score_intents(&a,&fwd2,0,squad,3,&ball,saF);
    ai_score_intents(&g,&back2,2,squad,3,&ball,sgB);
    ai_score_intents(&a,&back2,2,squad,3,&ball,saB);
    printf("{\"gaelic\":{\"lead\":[%.4f,%.4f],\"outlet\":[%.4f,%.4f],\"shape_fwd\":[%.4f,%.4f],\"shape_back\":[%.4f,%.4f],\"cfg\":{\"w\":%.1f,\"d\":%.1f,\"lead\":%.1f,\"out\":%.1f}},\n",
        gLead.target.x,gLead.target.z,gOutlet.target.x,gOutlet.target.z, sgF[AI_INTENT_SHAPE].target.x, sgF[AI_INTENT_SHAPE].target.z, sgB[AI_INTENT_SHAPE].target.x, sgB[AI_INTENT_SHAPE].target.z, g.formationWidthM,g.formationDepthM,g.leadDistanceM,g.outletLateralM);
    printf(" \"aussie\":{\"lead\":[%.4f,%.4f],\"outlet\":[%.4f,%.4f],\"shape_fwd\":[%.4f,%.4f],\"shape_back\":[%.4f,%.4f],\"cfg\":{\"w\":%.1f,\"d\":%.1f,\"lead\":%.1f,\"out\":%.1f}}\n",
        aLead.target.x,aLead.target.z,aOutlet.target.x,aOutlet.target.z, saF[AI_INTENT_SHAPE].target.x, saF[AI_INTENT_SHAPE].target.z, saB[AI_INTENT_SHAPE].target.x, saB[AI_INTENT_SHAPE].target.z, a.formationWidthM,a.formationDepthM,a.leadDistanceM,a.outletLateralM);
    printf("}\n");
    // also check team width: run ai_team_intents with 15 vs 18 spread and measure home dispersion via shape targets
    return 0;
}
"""

def build(tmp: pathlib.Path) -> pathlib.Path:
    src = tmp / "formation_check.c"
    src.write_text(C_PROG)
    binp = tmp / "formation_check"
    cmd = ["cc","-std=c99","-O2","-I",str(ROOT),str(src),str(ROOT/"shared/sports_core/ai_intent.c"),"-lm","-o",str(binp)]
    subprocess.run(cmd, check=True)
    return binp

def main():
    with tempfile.TemporaryDirectory() as td:
        tmp = pathlib.Path(td)
        prog = build(tmp)
        out = subprocess.run([str(prog), str(ROOT/"shared/sports_core/params/ai_gaelic.txt"), str(ROOT/"shared/sports_core/params/ai_aussie.txt")], capture_output=True, text=True, check=True).stdout
        data = json.loads(out)
        g = data["gaelic"]; a = data["aussie"]
        # cfg differs
        assert g["cfg"]["w"] == 30.0 and a["cfg"]["w"] == 42.0, g["cfg"]
        assert g["cfg"]["d"] == 65.0 and a["cfg"]["d"] == 80.0, data
        assert g["cfg"]["lead"] == 7.0 and a["cfg"]["lead"] == 12.0, data
        assert g["cfg"]["out"] == 10.0 and a["cfg"]["out"] == 14.0, data
        # lead target distance differs by 5 m (AFL pushes wider)
        assert abs(a["lead"][0] - g["lead"][0] - 5.0) < 0.01, f"lead diff {a['lead']} vs {g['lead']}"
        # outlet lateral differs by 4 m
        assert abs((g["outlet"][1] - a["outlet"][1]) - 4.0) < 0.01 or abs(a["outlet"][1] - g["outlet"][1]) == 4.0, f"outlet {g['outlet']} vs {a['outlet']}"
        # shape home: forward x = depth*0.35 → Gaelic 22.75 vs Aussie 28.0
        assert abs(g["shape_fwd"][0] - 22.75*0.85) < 0.5, f"gaelic fwd shape {g['shape_fwd']}"
        assert abs(a["shape_fwd"][0] - 28.0*0.85) < 0.5, f"aussie fwd shape {a['shape_fwd']}"
        assert a["shape_fwd"][0] > g["shape_fwd"][0] + 3.0, "AFL forward home must be deeper than Gaelic"
        assert g["shape_back"][0] < -18.0 and a["shape_back"][0] < -20.0, f"back shape {g['shape_back']} {a['shape_back']}"
        assert a["shape_back"][0] < g["shape_back"][0] - 2.0, "AFL back home deeper than Gaelic"
        print(f"  ok Gaelic narrow 30x65 lead7 outlet10 vs Aussie wide 42x80 lead12 outlet14")
        print(f"  ok lead target G {g['lead']} vs A {a['lead']} Δ 5.0 m")
        print(f"  ok outlet lateral G {g['outlet'][1]:.1f} vs A {a['outlet'][1]:.1f} Δ 4.0 m")
        print(f"  ok shape home FWD G {g['shape_fwd'][0]:.1f} vs A {a['shape_fwd'][0]:.1f}, BACK G {g['shape_back'][0]:.1f} vs A {a['shape_back'][0]:.1f}")
        print("AI formation packs tests passed.")

if __name__ == "__main__":
    try: main()
    except AssertionError as e:
        print(f"FAIL {e}", file=sys.stderr); sys.exit(1)
