/*
 * ai_outcome_collect.c — #831 outcome-training data collector (Hurling leg).
 *
 * Runs seeded rule-mode CPU-vs-CPU matches and dumps JSONL records
 *   {"f": [12 Q15 ints], "k": executed-intent 0..6, "v": realised value 0..1}
 * for the outcome-trained tactical model (train_tactical_ai.py --objective
 * outcome). Deterministic: same seeds -> same bytes.
 *
 * Executed-intent mapping (documented proxy, carrier/described player):
 *   KICKED          -> LEAD if ball flies forward >8 m/s else OUTLET
 *   HANDPASSED      -> SHORT
 *   HIGH_FIELD      -> MARK
 *   PICKUP          -> CONTEST if ball was loose in the last 2 ticks else SHAPE
 *   SOLOED/BOUNCED  -> SHAPE
 *   TACKLE          -> CONTEST for the winner (event_team's new carrier)
 *   every 12 ticks  -> COVER for the defender nearest the ball (non-possessing team)
 *   every 30 ticks  -> SHAPE for the carrier (carry state)
 * Realised value over a 15 s (900-tick) horizon for the labelled team:
 *   v = 0.6 * clip(score_delta / 2, 0, 1) + 0.4 * possession_fraction
 * with score = goals*3 + points. Rows whose horizon runs past the match end
 * are dropped.
 *
 * Usage: ai_outcome_collect [--smoke] [--write <out.jsonl>] [matches]
 *   default run is a smoke self-check; --write emits the full dataset.
 */
#include "game.h"
#include "ai_bridge.h"
#include "../../shared/sports_core/ai_intent.h"
#include "../../shared/sports_core/ai_intent_ml.h"
#ifdef GAA_CORRECTED_ROLES
#include "../../shared/gaa/gaa_role_map.h"
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define OC_TEAM 15 /* Hurling GAME_TEAM_SIZE */
#define OC_PLAYERS (2 * OC_TEAM)
#define OC_TICKS 3600
#define OC_HORIZON 900
#define OC_SEED_BASE 3822u
#define OC_MAX_ROWS 200000

typedef struct {
    int f[AAI_IN_DIMS];
    int k;
    int team;
    int tick;
} OcRow;

static int oc_use_corrected = 0;
static OcRow rows[OC_MAX_ROWS];
static int n_rows;

static void oc_features(const GameState *g, int team, int idx, int f[AAI_IN_DIMS])
{
    AiPlayerState all[OC_PLAYERS];
    AiBallState ball;
    int t, i, self = team * OC_TEAM + idx;
    for (t = 0; t < 2; ++t) for (i = 0; i < OC_TEAM; ++i) {
        AiPlayerState *p = &all[t * OC_TEAM + i];
        p->pos.x = g->players[t][i].x;
        p->pos.z = g->players[t][i].z;
#ifdef GAA_CORRECTED_ROLES
        p->role = oc_use_corrected ? gaa_corrected_role_hurling(i) : hurling_ai_legacy_role(i);
#else
        p->role = hurling_ai_legacy_role(i);
#endif
        p->stamina01 = g->players[t][i].stamina;
        p->onField = !g->players[t][i].off;
    }
    ball.pos.x = g->ball.x;
    ball.pos.z = g->ball.z;
    ball.teamInPossession = (g->ball_team == 0 || g->ball_team == 1) ? g->ball_team : -1;
    ai_ml_features(&all[self], self, all, OC_PLAYERS, &ball, f);
}

static void add_row(const GameState *g, int team, int idx, int k, int tick)
{
    OcRow *r;
    if (n_rows >= OC_MAX_ROWS) return;
    if (team < 0 || team > 1 || idx < 0 || idx >= OC_TEAM) return;
    if (g->players[team][idx].off) return;
    r = &rows[n_rows++];
    oc_features(g, team, idx, r->f);
    r->k = k;
    r->team = team;
    r->tick = tick;
}

static int nearest_defender(const GameState *g, int team)
{
    int i, best = -1;
    float best_d = 1e9f;
    for (i = 0; i < OC_TEAM; ++i) {
        float dx, dz, d;
        if (g->players[team][i].off) continue;
        dx = g->players[team][i].x - g->ball.x;
        dz = g->players[team][i].z - g->ball.z;
        d = dx * dx + dz * dz;
        if (d < best_d) { best_d = d; best = i; }
    }
    return best;
}

int main(int argc, char **argv)
{
    const char *out_path = "tests/data/ai_outcome_hurling.jsonl";
    int write = 0, smoke = 0, matches = 8, m, argi;
    FILE *f = NULL;
    long emitted = 0, sampled = 0;

    for (argi = 1; argi < argc; ++argi) {
        if (!strcmp(argv[argi], "--write")) { write = 1; if (argi + 1 < argc) out_path = argv[++argi]; }
        else if (!strcmp(argv[argi], "--smoke")) smoke = 1;
        else if (!strcmp(argv[argi], "--corrected")) oc_use_corrected = 1;
        else matches = atoi(argv[argi]);
    }
    if (smoke && matches > 2) matches = 2;
    if (write) {
        f = fopen(out_path, "w");
        if (!f) { fprintf(stderr, "cannot write %s\n", out_path); return 3; }
    }

    for (m = 0; m < matches; ++m) {
        GameState g;
        int t, prev_event = 0, prev_bt = -1, loose_t = -10;
        int score0[OC_TICKS + 1], score1[OC_TICKS + 1], bt[OC_TICKS + 1];
        int base = n_rows;
        (void)base;
        game_init(&g);
        g.rng = OC_SEED_BASE + (unsigned)m * 7919u;
        g.team_selected[0] = 9;
        g.team_selected[1] = 10;
        g.selected_player = 9;
        g.tactical_ai = 1;
        g.ai_support = 1; /* frontend default: support runs + marking */
        score0[0] = 0; score1[0] = 0; bt[0] = -1;
        for (t = 0; t < OC_TICKS; ++t) {
            int ev, carrier_t, carrier_i;
            game_update_two(&g, NULL, NULL, 1.0f / 60.0f);
            score0[t + 1] = g.team_goals[0] * 3 + g.team_points[0];
            score1[t + 1] = g.team_goals[1] * 3 + g.team_points[1];
            bt[t + 1] = (g.ball_team == 0 || g.ball_team == 1) ? g.ball_team : -1;
            if (bt[t + 1] == -1) loose_t = t;
            ev = g.event;
            carrier_t = g.ball_team;
            carrier_i = g.ball_player;
            if (ev == GAME_EVENT_KICKED && (carrier_t == 0 || carrier_t == 1)) {
                float fwd = g.ball.velocity_x * (carrier_t == 0 ? 1.0f : -1.0f);
                add_row(&g, carrier_t, carrier_i, fwd > 8.0f ? AI_INTENT_LEAD : AI_INTENT_OUTLET, t);
            } else if (ev == GAME_EVENT_HANDPASSED && (carrier_t == 0 || carrier_t == 1)) {
                add_row(&g, carrier_t, carrier_i, AI_INTENT_SHORT, t);
            } else if (ev == GAME_EVENT_HIGH_FIELD && (carrier_t == 0 || carrier_t == 1)) {
                add_row(&g, carrier_t, carrier_i, AI_INTENT_MARK, t);
            } else if (ev == GAME_EVENT_PICKUP && (carrier_t == 0 || carrier_t == 1)) {
                add_row(&g, carrier_t, carrier_i,
                        (t - loose_t <= 2) ? AI_INTENT_CONTEST : AI_INTENT_SHAPE, t);
            } else if (ev == GAME_EVENT_SOLOED && (carrier_t == 0 || carrier_t == 1)) {
                add_row(&g, carrier_t, carrier_i, AI_INTENT_SHAPE, t);
            } else if (ev == GAME_EVENT_TACKLE && (carrier_t == 0 || carrier_t == 1)) {
                add_row(&g, carrier_t, carrier_i, AI_INTENT_CONTEST, t);
            }
            if ((carrier_t == 0 || carrier_t == 1) && t % 30 == 0)
                add_row(&g, carrier_t, carrier_i, AI_INTENT_SHAPE, t);
            if ((carrier_t == 0 || carrier_t == 1) && t % 12 == 0) {
                int def_team = 1 - carrier_t;
                int di = nearest_defender(&g, def_team);
                if (di >= 0) add_row(&g, def_team, di, AI_INTENT_COVER, t);
            }
            prev_event = ev;
            prev_bt = bt[t + 1];
            (void)prev_event;
            (void)prev_bt;
        }
        /* emit rows for this match with realised values */
        if (f) {
            int i;
            for (i = 0; i < n_rows; ++i) {
                OcRow *r = &rows[i];
                int t0 = r->tick, t1 = t0 + OC_HORIZON;
                int s0, s1, p, poss = 0, j;
                float v;
                if (r->k < 0) continue;
                if (t1 > OC_TICKS) continue;
                s0 = (r->team == 0 ? score0[t0] : score1[t0]);
                s1 = (r->team == 0 ? score0[t1] : score1[t1]);
                for (p = t0; p < t1; ++p) if (bt[p + 1] == r->team) poss++;
                v = 0.6f * (float)((s1 - s0) > 2 ? 2 : (s1 - s0) < 0 ? 0 : (s1 - s0)) / 2.0f
                  + 0.4f * (float)poss / (float)OC_HORIZON;
                fprintf(f, "{\"f\": [%d", r->f[0]);
                for (j = 1; j < AAI_IN_DIMS; ++j) fprintf(f, ", %d", r->f[j]);
                fprintf(f, "], \"k\": %d, \"v\": %.4f}\n", r->k, (double)v);
                emitted++;
            }
        }
        sampled += n_rows;
        n_rows = 0;
    }
    if (f) {
        fclose(f);
        printf("ai_outcome_collect: wrote %ld records to %s (%d matches)\n", emitted, out_path, matches);
    } else {
        printf("ai_outcome_collect: smoke ok (%d matches, %ld rows sampled, no write)\n", matches, sampled);
    }
    return 0;
}
