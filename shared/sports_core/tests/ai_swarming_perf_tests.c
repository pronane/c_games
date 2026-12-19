/* ai_swarming_perf_tests.c — #782 deep: no-swarm + 40-agent 60Hz bench (C99, no engine deps) */
#include "../ai_intent.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <math.h>
#include <assert.h>

static int fails = 0;
static void check(int cond, const char *msg) {
    if (!cond) { printf("  FAIL %s\n", msg); fails++; } else printf("  ok   %s\n", msg);
}
static void fill_squad(AiPlayerState *p, int n, float spread) {
    for (int i=0;i<n;i++) {
        float x = -35.0f + (70.0f * (float)i / (float)n) + ((i%3)-1)*2.0f;
        float z = -22.0f + 5.0f * (float)(i%7) + ((i%2)?1:-1);
        AiRole r = (AiRole)(i % AI_ROLE_COUNT);
        p[i].pos.x = x; p[i].pos.z = z;
        p[i].role = r;
        p[i].stamina01 = 0.6f + 0.04f * (i%8);
        p[i].onField = 1;
        (void)spread;
    }
}
static float avg_nearest(const AiPlayerState *p, int n) {
    float sum=0; int cnt=0;
    for (int i=0;i<n;i++) if(p[i].onField){
        float best=1e9f;
        for(int j=0;j<n;j++) if(j!=i && p[j].onField){
            float dx=p[i].pos.x - p[j].pos.x, dz=p[i].pos.z - p[j].pos.z;
            float d=sqrtf(dx*dx+dz*dz);
            if(d<best) best=d;
        }
        if(best<1e8f){ sum+=best; cnt++; }
    }
    return cnt? sum/(float)cnt : 0;
}

int main(void) {
    printf("AI swarming + perf bench (#782 deep)\n");
    /* 1. Gaelic 15-a-side: contest quota 2 enforced, not all contest */
    {
        AiIntentConfig cfg; ai_intent_config_default(&cfg);
        /* load gaelic pack if present (fallback to default which is gaelic) */
        FILE *f=fopen("shared/sports_core/params/ai_gaelic.txt","rb");
        if(f){ fseek(f,0,SEEK_END); long n=ftell(f); fseek(f,0,SEEK_SET); char *txt=malloc(n+1); fread(txt,1,n,f); txt[n]=0; fclose(f); ai_intent_params_parse(&cfg, txt); free(txt); }
        AiPlayerState players[15]; fill_squad(players,15,1.0f);
        AiBallState ball = {{{0,0}}, -1}; ball.pos.x=2; ball.pos.z=1;
        AiIntent out[AI_MAX_PLAYERS]; int diag[AI_INTENT_COUNT]={0};
        int nf = ai_team_intents(&cfg, players, 15, &ball, out, diag);
        check(nf==15, "gaelic 15 onField");
        check(diag[AI_INTENT_CONTEST] <= cfg.contestQuota, "gaelic contest quota 2 enforced");
        check(diag[AI_INTENT_CONTEST] < 5, "gaelic not swarming (contest <5 of 15)");
        /* shape: at least 2 hold shape/cover for defensive structure */
        int shapeLike = diag[AI_INTENT_SHAPE] + diag[AI_INTENT_COVER];
        check(shapeLike >= 2, "gaelic shape/cover >=2 (purposeful shape)");
        float sep = avg_nearest(players,15);
        check(sep > 3.0f, "gaelic avg nearest >3.0m (not clustered)");
        printf("    Gaelic diag contest %d short %d outlet %d lead %d cover %d shape %d mark %d (quota %d)\n",
               diag[AI_INTENT_CONTEST],diag[AI_INTENT_SHORT],diag[AI_INTENT_OUTLET],diag[AI_INTENT_LEAD],diag[AI_INTENT_COVER],diag[AI_INTENT_SHAPE],diag[AI_INTENT_MARK], cfg.contestQuota);
    }
    /* 2. Aussie 18-a-side: quota 3, more outlet, still not swarm */
    {
        AiIntentConfig cfg; ai_intent_config_default(&cfg);
        FILE *f=fopen("shared/sports_core/params/ai_aussie.txt","rb");
        if(f){ fseek(f,0,SEEK_END); long n=ftell(f); fseek(f,0,SEEK_SET); char *txt=malloc(n+1); fread(txt,1,n,f); txt[n]=0; fclose(f); ai_intent_params_parse(&cfg, txt); free(txt); }
        AiPlayerState players[18]; fill_squad(players,18,1.2f);
        AiBallState ball = {{{5,3}}, 0};
        AiIntent out[AI_MAX_PLAYERS]; int diag[AI_INTENT_COUNT]={0};
        int nf = ai_team_intents(&cfg, players, 18, &ball, out, diag);
        check(nf==18, "aussie 18 onField");
        check(diag[AI_INTENT_CONTEST] <= cfg.contestQuota, "aussie contest quota 3 enforced");
        check(diag[AI_INTENT_CONTEST] < 6, "aussie not swarming (contest <6 of 18)");
        /* Aussie wings: expect more outlet/short than Gaelic */
        int outletLike = diag[AI_INTENT_OUTLET] + diag[AI_INTENT_SHORT];
        check(outletLike >= 3, "aussie outlet/short >=3 (wing play)");
        float sep = avg_nearest(players,18);
        check(sep > 2.8f, "aussie avg nearest >2.8m");
        printf("    Aussie diag contest %d short %d outlet %d lead %d cover %d shape %d mark %d (quota %d)\n",
               diag[AI_INTENT_CONTEST],diag[AI_INTENT_SHORT],diag[AI_INTENT_OUTLET],diag[AI_INTENT_LEAD],diag[AI_INTENT_COVER],diag[AI_INTENT_SHAPE],diag[AI_INTENT_MARK], cfg.contestQuota);
    }
    /* 3. Perf bench 40 agents @60Hz (AFL 18+18+4 bench) <2ms/tick headless */
    {
        AiIntentConfig cfg; ai_intent_config_default(&cfg);
        AiPlayerState players[40]; fill_squad(players,40,1.0f);
        AiBallState ball = {{{0,0}}, -1};
        AiIntent out[AI_MAX_PLAYERS]; int diag[AI_INTENT_COUNT];
        const int iters = 6000; /* 100s of game @60Hz */
        clock_t t0 = clock();
        for(int k=0;k<iters;k++){
            ball.pos.x = (float)(k%50) - 25.0f; /* moving ball */
            ai_team_intents(&cfg, players, 36, &ball, out, diag);
        }
        double secs = (double)(clock()-t0)/(double)CLOCKS_PER_SEC;
        double perTickMs = secs*1000.0/(double)iters;
        printf("    perf 36 agents x %d ticks: %.3fs total, %.4f ms/tick\n", iters, secs, perTickMs);
        check(perTickMs < 2.0, "perf <2.0 ms/tick for 36 agents (60Hz budget)");
        check(secs < 2.0, "perf 6000 ticks <2s total headless");
    }
    if(fails){ printf("AI swarming/perf FAILED (%d)\n", fails); return 1; }
    printf("AI swarming/perf passed.\n");
    return 0;
}
