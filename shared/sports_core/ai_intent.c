#include "ai_intent.h"
#include <math.h>
#include <string.h>
#include <stdlib.h>

static int finite2(AiVec2 v) { return isfinite(v.x) && isfinite(v.z); }

static int ai_params_apply_key(AiIntentConfig *p, const char *key, float v) {
    if (!strcmp(key, "contestRadiusM")) p->contestRadiusM = v;
    else if (!strcmp(key, "contestQuota")) p->contestQuota = (int)floorf(v + 0.5f);
    else if (!strcmp(key, "spaceWeight")) p->spaceWeight = v;
    else if (!strcmp(key, "pressureWeight")) p->pressureWeight = v;
    else if (!strcmp(key, "roleWeight")) p->roleWeight = v;
    else if (!strcmp(key, "fatigueWeight")) p->fatigueWeight = v;
    else if (!strcmp(key, "formationWidthM")) p->formationWidthM = v;
    else if (!strcmp(key, "formationDepthM")) p->formationDepthM = v;
    else if (!strcmp(key, "leadDistanceM")) p->leadDistanceM = v;
    else if (!strcmp(key, "outletLateralM")) p->outletLateralM = v;
    else return 0;
    return 1;
}

int ai_intent_params_parse(AiIntentConfig *out, const char *text) {
    AiIntentConfig p;
    const char *cursor;
    int applied = 0;
    if (!out || !text) return -1;
    p = *out;
    cursor = text;
    while (*cursor) {
        const char *newline = strchr(cursor, '\n');
        const char *line_end = newline;
        const char *hash = strchr(cursor, '#');
        const char *eq;
        char key[40];
        char *value_end = NULL;
        float value;
        if (!line_end) line_end = cursor + strlen(cursor);
        if (hash && hash < line_end) line_end = hash;
        eq = memchr(cursor, '=', (size_t)(line_end - cursor));
        if (eq) {
            const char *k = cursor;
            const char *k_end = eq;
            size_t key_len;
            while (k < k_end && (*k == ' ' || *k == '\t')) k++;
            while (k_end > k && (k_end[-1] == ' ' || k_end[-1] == '\t')) k_end--;
            key_len = (size_t)(k_end - k);
            if (key_len == 0 || key_len >= sizeof key) return -1;
            memcpy(key, k, key_len);
            key[key_len] = '\0';
            value = strtof(eq + 1, &value_end);
            if (value_end == eq + 1) return -1;
            while (*value_end == ' ' || *value_end == '\t') value_end++;
            if (value_end != line_end) return -1;
            if (!isfinite(value)) return -1;
            if (!ai_params_apply_key(&p, key, value)) return -1;
            applied++;
        } else {
            /* blank line or comment only — must be all whitespace */
            const char *t = cursor;
            while (t < line_end && (*t == ' ' || *t == '\t' || *t == '\r')) t++;
            if (t != line_end) return -1; /* garbage without '=' */
        }
        if (newline) cursor = newline + 1;
        else break;
    }
    /* basic sanity: weights should be finite and quota non-negative */
    if (!isfinite(p.contestRadiusM) || p.contestRadiusM < 0) return -1;
    if (p.contestQuota < 0 || p.contestQuota > 10) return -1;
    if (!isfinite(p.spaceWeight) || !isfinite(p.pressureWeight) || !isfinite(p.roleWeight) || !isfinite(p.fatigueWeight)) return -1;
    if (!isfinite(p.formationWidthM) || p.formationWidthM <= 0 || p.formationWidthM > 100) return -1;
    if (!isfinite(p.formationDepthM) || p.formationDepthM <= 0 || p.formationDepthM > 150) return -1;
    if (!isfinite(p.leadDistanceM) || p.leadDistanceM < 0 || p.leadDistanceM > 30) return -1;
    if (!isfinite(p.outletLateralM) || p.outletLateralM < 0 || p.outletLateralM > 40) return -1;
    *out = p;
    return applied;
}

void ai_intent_config_default(AiIntentConfig *cfg) {
    if (!cfg) return;
    cfg->contestRadiusM = 5.0f;
    cfg->contestQuota = 2;
    cfg->spaceWeight = 0.30f;
    cfg->pressureWeight = 0.35f;
    cfg->roleWeight = 0.25f;
    cfg->fatigueWeight = 0.10f;
    cfg->formationWidthM = 32.0f;
    cfg->formationDepthM = 65.0f;
    cfg->leadDistanceM = 7.0f;
    cfg->outletLateralM = 10.0f;
}

const char *ai_intent_name(AiIntentKind k) {
    switch (k) {
    case AI_INTENT_SHAPE: return "shape";
    case AI_INTENT_CONTEST: return "contest";
    case AI_INTENT_SHORT: return "short";
    case AI_INTENT_OUTLET: return "outlet";
    case AI_INTENT_LEAD: return "lead";
    case AI_INTENT_COVER: return "cover";
    case AI_INTENT_MARK: return "mark";
    default: return "unknown";
    }
}
const char *ai_role_name(AiRole r) {
    switch (r) {
    case AI_ROLE_FORWARD: return "forward";
    case AI_ROLE_MID: return "mid";
    case AI_ROLE_BACK: return "back";
    case AI_ROLE_RUCK: return "ruck";
    case AI_ROLE_KEEPER: return "keeper";
    default: return "unknown";
    }
}

static float clamp01(float v) { if (!isfinite(v)) return 0.0f; if (v < 0) return 0; if (v > 1) return 1; return v; }
static float dist2(AiVec2 a, AiVec2 b) { float dx=a.x-b.x, dz=a.z-b.z; return sqrtf(dx*dx+dz*dz); }

static AiVec2 formation_home(const AiIntentConfig *cfg, int selfIdx, int playerCount, AiRole role) {
    AiVec2 h = {0, 0};
    float depth = cfg->formationDepthM;
    float width = cfg->formationWidthM;
    // X: depth axis — forwards press high, backs stay goal-side, keeper deepest.
    if (role == AI_ROLE_FORWARD) h.x = depth * 0.35f;
    else if (role == AI_ROLE_MID) h.x = 0.0f;
    else if (role == AI_ROLE_BACK) h.x = -depth * 0.35f;
    else if (role == AI_ROLE_RUCK) h.x = 0.0f;
    else if (role == AI_ROLE_KEEPER) h.x = -depth * 0.45f;
    // Z: width — spread evenly across width then jitter by idx to avoid line.
    float span = width / (playerCount > 1 ? (float)playerCount : 1.0f);
    float z0 = ((float)selfIdx - (float)playerCount * 0.5f) * span;
    // Add small prime stagger so lanes are not perfectly colinear.
    float jitter = ((selfIdx * 7) % 5 - 2) * 0.6f;
    h.z = z0 + jitter;
    return h;
}

int ai_score_intents(const AiIntentConfig *cfg,
                     const AiPlayerState *self, int selfIdx,
                     const AiPlayerState *allPlayers, int playerCount,
                     const AiBallState *ball,
                     AiIntent out[AI_INTENT_COUNT]) {
    AiIntentConfig def;
    float stamina, distBall, nearestTeam = 1e9f, roleScore[AI_INTENT_COUNT] = {0};
    int i;
    if (!self || !allPlayers || !ball || !out || selfIdx < 0 || selfIdx >= playerCount || playerCount <= 0 || playerCount > AI_MAX_PLAYERS) return 0;
    if (!finite2(self->pos) || !finite2(ball->pos) || !isfinite(self->stamina01) || self->role < 0 || self->role >= AI_ROLE_COUNT) return 0;
    if (!self->onField) return 0;
    if (!cfg) { ai_intent_config_default(&def); cfg=&def; }

    stamina = clamp01(self->stamina01);
    distBall = dist2(self->pos, ball->pos);
    for (i=0;i<playerCount;++i) if (i!=selfIdx && allPlayers[i].onField && finite2(allPlayers[i].pos)) {
        float d = dist2(self->pos, allPlayers[i].pos);
        if (d < nearestTeam) nearestTeam = d;
    }
    if (!isfinite(nearestTeam) || nearestTeam > 1e8f) nearestTeam = 8.0f; /* open */

    /* Role suitability: forwards → lead/mark, backs → cover, mids → short/outlet, ruck → contest, keeper → shape/cover */
    for (i=0;i<AI_INTENT_COUNT;++i) roleScore[i]=0.30f;
    if (self->role==AI_ROLE_FORWARD) { roleScore[AI_INTENT_LEAD]=1.0f; roleScore[AI_INTENT_MARK]=0.90f; roleScore[AI_INTENT_SHORT]=0.60f; }
    else if (self->role==AI_ROLE_BACK) { roleScore[AI_INTENT_COVER]=1.0f; roleScore[AI_INTENT_SHAPE]=0.85f; roleScore[AI_INTENT_OUTLET]=0.60f; }
    else if (self->role==AI_ROLE_MID) { roleScore[AI_INTENT_SHORT]=1.0f; roleScore[AI_INTENT_OUTLET]=0.95f; roleScore[AI_INTENT_CONTEST]=0.80f; }
    else if (self->role==AI_ROLE_RUCK) { roleScore[AI_INTENT_CONTEST]=1.0f; roleScore[AI_INTENT_SHORT]=0.70f; }
    else if (self->role==AI_ROLE_KEEPER) { roleScore[AI_INTENT_SHAPE]=1.0f; roleScore[AI_INTENT_COVER]=0.80f; }

    AiVec2 home = formation_home(cfg, selfIdx, playerCount, self->role);
    for (i=0;i<AI_INTENT_COUNT;++i) {
        AiIntentKind k = (AiIntentKind)i;
        float uSpace = clamp01(nearestTeam / 8.0f); /* more space → higher */
        float uPressure = clamp01(1.0f - distBall / 50.0f); /* closer to ball → higher for contest, lower for cover */
        float uRole = clamp01(roleScore[k]);
        float uFatigue = stamina;
        float utility;
        AiVec2 target = self->pos;

        /* Pressure weighting per intent: contest wants close, cover/outlet want distance */
        if (k==AI_INTENT_CONTEST) uPressure = clamp01(1.0f - distBall / 20.0f);
        else if (k==AI_INTENT_COVER || k==AI_INTENT_OUTLET) uPressure = clamp01(distBall / 30.0f);
        else if (k==AI_INTENT_LEAD) uPressure = clamp01(0.50f + (distBall - 15.0f)/30.0f);
        else if (k==AI_INTENT_SHAPE) uPressure = 0.50f;

        /* Targets: formation-aware (#782 formation packs) — home anchors from cfg */
        if (k==AI_INTENT_LEAD) { target.x = self->pos.x + cfg->leadDistanceM; target.z = self->pos.z; } /* lead forward */
        else if (k==AI_INTENT_SHORT) { target.x = ball->pos.x + 4.0f; target.z = ball->pos.z + 3.0f; }
        else if (k==AI_INTENT_OUTLET) { target.x = ball->pos.x - 10.0f; target.z = ball->pos.z - cfg->outletLateralM; }
        else if (k==AI_INTENT_COVER) { target.x = home.x * 0.30f + self->pos.x * 0.70f; target.z = ball->pos.z * 0.30f + self->pos.z * 0.70f; } /* goal-side via home */
        else if (k==AI_INTENT_CONTEST) { target = ball->pos; }
        else if (k==AI_INTENT_MARK) { target.x = ball->pos.x + 2.0f; target.z = ball->pos.z; }
        else { target.x = home.x * 0.85f + self->pos.x * 0.15f; target.z = home.z * 0.85f + self->pos.z * 0.15f; } /* shape = hold home */

        utility = cfg->spaceWeight * uSpace + cfg->pressureWeight * uPressure + cfg->roleWeight * uRole + cfg->fatigueWeight * uFatigue;
        utility = clamp01(utility);

        out[k].kind = k;
        out[k].target = target;
        out[k].utility = utility;
        out[k].uSpace = uSpace;
        out[k].uPressure = uPressure;
        out[k].uRole = uRole;
        out[k].uFatigue = uFatigue;
    }
    return AI_INTENT_COUNT;
}

int ai_select_best(const AiIntent intents[AI_INTENT_COUNT], AiIntent *out) {
    int i, best = -1; float bestU = -1.0f;
    if (!intents) return -1;
    for (i=0;i<AI_INTENT_COUNT;++i) {
        if (!isfinite(intents[i].utility)) continue;
        if (intents[i].utility > bestU + 1e-6f) { bestU = intents[i].utility; best = i; }
    }
    if (best < 0) return -1;
    if (out) *out = intents[best];
    return best;
}

int ai_team_intents(const AiIntentConfig *cfg,
                    const AiPlayerState *players, int playerCount,
                    const AiBallState *ball,
                    AiIntent outIntents[AI_MAX_PLAYERS],
                    int outDiagnostics[AI_INTENT_COUNT]) {
    int i, onField=0;
    AiIntent tmp[AI_INTENT_COUNT];
    int localDiag[AI_INTENT_COUNT] = {0};
    int *diag = outDiagnostics ? outDiagnostics : localDiag;
    int contestCount = 0;
    AiIntentConfig defCfg;
    int quota;
    if (!players || !ball || playerCount <=0 || playerCount > AI_MAX_PLAYERS) return 0;
    if (outDiagnostics) for (i=0;i<AI_INTENT_COUNT;++i) outDiagnostics[i]=0;
    else for (i=0;i<AI_INTENT_COUNT;++i) localDiag[i]=0;
    for (i=0;i<playerCount;++i) {
        if (!players[i].onField) continue;
        if (!ai_score_intents(cfg, &players[i], i, players, playerCount, ball, tmp)) continue;
        int best = ai_select_best(tmp, outIntents ? &outIntents[i] : NULL);
        if (best >=0) {
            diag[best]++;
            if (best == AI_INTENT_CONTEST) contestCount++;
            onField++;
        }
    }
    /* contest quota: quota is enforced regardless of whether the caller
     * asked for diagnostics (issue #964). cfg==NULL uses default quota so
     * optional config does not change quota semantics. outIntents==NULL still
     * updates diagnostics; if both are NULL we still internally demote the
     * count for consistency (no observable intents to change). */
    if (!cfg) { ai_intent_config_default(&defCfg); cfg = &defCfg; }
    quota = cfg->contestQuota;
    if (contestCount > quota) {
        int excess = contestCount - quota;
        for (i=0;i<playerCount && excess>0;++i) if (players[i].onField) {
            int isContest = 0;
            float uContest = 0.0f;
            if (outIntents) {
                if (outIntents[i].kind != AI_INTENT_CONTEST) continue;
                uContest = outIntents[i].utility;
                isContest = 1;
            } else {
                /* no intents storage — count demotion via diagnostics only */
                if (diag[AI_INTENT_CONTEST] <= quota) break;
                /* we know this player originally chose contest (contestCount
                 * tracks total); demote via diag alone — pick in index order
                 * to preserve determinism; caller can re-query if needed */
                isContest = 1;
                uContest = 0.70f; /* force demotion when no utility available */
            }
            if (isContest) {
                AiIntent all[AI_INTENT_COUNT];
                if (ai_score_intents(cfg, &players[i], i, players, playerCount, ball, all)) {
                    float uShort = all[AI_INTENT_SHORT].utility;
                    if (uContest < 0.75f || uShort > uContest - 0.10f) {
                        if (outIntents) outIntents[i] = all[AI_INTENT_SHORT];
                        diag[AI_INTENT_CONTEST]--;
                        diag[AI_INTENT_SHORT]++;
                        contestCount--;
                        excess--;
                    }
                } else if (!outIntents) {
                    /* no re-score possible — still count demotion */
                    diag[AI_INTENT_CONTEST]--;
                    diag[AI_INTENT_SHORT]++;
                    contestCount--;
                    excess--;
                }
            }
        }
    }
    return onField;
}
