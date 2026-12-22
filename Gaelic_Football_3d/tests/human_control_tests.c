/*
 * human_control_tests.c — #918. Tactical intent (rule, learned, hybrid) must
 * not move a human-controlled player. The stick is the only writer of that
 * shirt's motion, including after a player switch, a possession change and a
 * restart. Fixed step is 1/60 s. CPU shirts, including a CPU selection, still
 * take intent.
 */
#include "game.h"
#include "ai_adapter.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int fails = 0;

static void check(int cond, const char *what)
{
    if (!cond) { printf("FAIL: %s\n", what); fails++; }
}

#define DT (1.0f / 60.0f)
#define RUN_SPEED 7.0f
#define CARRY_SCALE 0.95f

static void check_pose(const GamePlayer *p, float x, float z, float fx, float fz,
                       float mv, const char *what)
{
    if (p->x != x || p->z != z || p->facing_x != fx || p->facing_z != fz || p->movement != mv) {
        printf("FAIL: %s\n  got x=%.8f z=%.8f fx=%.8f fz=%.8f mv=%.8f\n"
               "  exp x=%.8f z=%.8f fx=%.8f fz=%.8f mv=%.8f\n",
               what, p->x, p->z, p->facing_x, p->facing_z, p->movement, x, z, fx, fz, mv);
        fails++;
    }
}

/* Same arithmetic as step_human_move for a plain stick (no sprint, jockey,
 * pickup, shield or stumble; full stamina; role scale 1). */
static void predict_stick(float *x, float *z, float *fx, float *fz, float *mv,
                          float mx, float mz, int carrying, int restart)
{
    float len = sqrtf(mx * mx + mz * mz);
    if (len > 1.0f) { mx /= len; mz /= len; len = 1.0f; }
    if (len > 0.01f) {
        float speed = RUN_SPEED * (carrying ? CARRY_SCALE : 1.0f);
        *fx = mx / len;
        *fz = mz / len;
        if (restart && carrying) {
            *mv = 0.0f;
        } else {
            float step = speed * len * DT;
            *mv = len;
            *x += *fx * step;
            *z += *fz * step;
        }
    } else {
        *mv *= 0.2f;
    }
}

static void snap(const GamePlayer *p, float *x, float *z, float *fx, float *fz, float *mv)
{
    *x = p->x; *z = p->z; *fx = p->facing_x; *fz = p->facing_z; *mv = p->movement;
}

static void park(GameState *g)
{
    int t, i;
    for (t = 0; t < 2; t++) {
        for (i = 0; i < GAME_TEAM_SIZE; i++) {
            GamePlayer *p = &g->players[t][i];
            p->x = 8.0f + (float)i * 2.2f;
            p->z = t == 0 ? 3.5f : 81.0f;
            p->facing_x = 1.0f;
            p->facing_z = 0.0f;
            p->movement = 0.0f;
            p->action = GAME_ACT_NONE;
            p->action_time = 0.0f;
            p->off = 0;
            p->stamina = 1.0f;
            p->jump_time = 0.0f;
            p->stumble_time = 0.0f;
            p->shielding = 0;
        }
    }
}

static void give_ball(GameState *g, int team, int player)
{
    g->ball_team = team;
    g->ball_player = player;
    g->ball.x = g->players[team][player].x;
    g->ball.z = g->players[team][player].z;
    g->ball.height = 1.05f;
    g->ball.velocity_x = 0.0f;
    g->ball.velocity_z = 0.0f;
    g->ball.velocity_y = 0.0f;
    g->ball.curve = 0.0f;
    g->ball.in_flight = 0;
    g->steps_carried = 0;
    g->step_time = 0.0f;
    g->restart_pending = 0;
    g->restart_type = GAME_RESTART_NONE;
    g->pickup_team = -1;
    g->pickup_player = -1;
}

static void arm(GameState *g, const AiMlModel *model, AiMlMode mode)
{
    game_init(g);
    g->rng = 0x918u;
    g->tactical_ai = 1;
    g->ai_support = 0;
    g->enforce_three_v_three = 0;
    g->solo_rhythm = 0;
    ga_ai_matcher(model, mode);
}

static void tick_team(GameState *g, int team, float mx, float mz)
{
    GameInput in;
    memset(&in, 0, sizeof in);
    in.move_x = mx;
    in.move_z = mz;
    if (team == 0) game_update_two(g, &in, NULL, DT);
    else game_update_two(g, NULL, &in, DT);
}

static GamePlayer *shirt(GameState *g, int team, int idx)
{
    return &g->players[team][idx];
}

static void select_shirt(GameState *g, int team, int idx)
{
    if (team == 0) game_select_player(g, idx);
    else g->team_selected[team] = idx;
}

static int controlled_idx(const GameState *g, int team)
{
    return team == 0 ? g->selected_player : g->team_selected[1];
}

/* Issue repro: idle inputs, tactical-only, both teams human. Selected 8 and
 * carrier 9 must stay put for either side in possession. */
static void test_idle_issue(const AiMlModel *model, AiMlMode mode, int poss)
{
    GameState g;
    GameInput idle;
    char label[96];
    arm(&g, model, mode);
    g.selected_player = 8;
    g.team_selected[0] = 8;
    g.team_selected[1] = 8;
    park(&g);
    g.players[0][8].x = 65.0f; g.players[0][8].z = 30.0f;
    g.players[1][8].x = 65.0f; g.players[1][8].z = 30.0f;
    g.players[poss][9].x = 80.0f; g.players[poss][9].z = 42.0f;
    give_ball(&g, poss, 9);
    memset(&idle, 0, sizeof idle);
    game_update_two(&g, &idle, &idle, DT);
    snprintf(label, sizeof label, "mode %d poss %d home selected stays", (int)mode, poss);
    check_pose(&g.players[0][8], 65.0f, 30.0f, 1.0f, 0.0f, 0.0f, label);
    snprintf(label, sizeof label, "mode %d poss %d away selected stays", (int)mode, poss);
    check_pose(&g.players[1][8], 65.0f, 30.0f, 1.0f, 0.0f, 0.0f, label);
    snprintf(label, sizeof label, "mode %d poss %d human carrier stays", (int)mode, poss);
    check_pose(&g.players[poss][9], 80.0f, 42.0f, 1.0f, 0.0f, 0.0f, label);
}

/* Adapter itself: human shirts are not written; some AI shirt is. */
static void test_adapter_ownership(const AiMlModel *model, AiMlMode mode)
{
    GameState g;
    float before[2][GAME_TEAM_SIZE][2];
    int t, i, ai_moved = 0;
    arm(&g, model, mode);
    g.human_team[0] = 1;
    g.human_team[1] = 1;
    g.selected_player = 8;
    g.team_selected[0] = 8;
    g.team_selected[1] = 8;
    park(&g);
    g.players[0][8].x = 65.0f; g.players[0][8].z = 30.0f;
    g.players[1][8].x = 65.0f; g.players[1][8].z = 30.0f;
    g.players[0][9].x = 80.0f; g.players[0][9].z = 42.0f;
    give_ball(&g, 0, 9);
    g.players[0][4].x = 12.0f; g.players[0][4].z = 12.0f;
    g.players[1][4].x = 18.0f; g.players[1][4].z = 70.0f;
    for (t = 0; t < 2; t++) {
        for (i = 0; i < GAME_TEAM_SIZE; i++) {
            before[t][i][0] = g.players[t][i].x;
            before[t][i][1] = g.players[t][i].z;
        }
    }
    check(ga_ai_update_shared(&g, NULL, DT) > 0, "adapter assigns AI shirts");
    check_pose(&g.players[0][8], 65.0f, 30.0f, 1.0f, 0.0f, 0.0f, "adapter skips home selected");
    check_pose(&g.players[1][8], 65.0f, 30.0f, 1.0f, 0.0f, 0.0f, "adapter skips away selected");
    check_pose(&g.players[0][9], 80.0f, 42.0f, 1.0f, 0.0f, 0.0f, "adapter skips human carrier");
    for (t = 0; t < 2; t++) {
        for (i = 0; i < GAME_TEAM_SIZE; i++) {
            int owned = (i == g.team_selected[t]) || (t == 0 && i == g.selected_player) ||
                        (g.ball_team == t && g.ball_player == i);
            if (owned) continue;
            if (g.players[t][i].x != before[t][i][0] || g.players[t][i].z != before[t][i][1])
                ai_moved = 1;
        }
    }
    check(ai_moved, "adapter still moves an AI-controlled shirt");

    /* CPU selection is AI-controlled and must still take intent. */
    arm(&g, model, mode);
    g.human_team[0] = 0;
    g.human_team[1] = 0;
    g.selected_player = 8;
    g.team_selected[0] = 8;
    g.team_selected[1] = 10;
    park(&g);
    g.players[0][8].x = 12.0f; g.players[0][8].z = 12.0f;
    g.players[1][10].x = 18.0f; g.players[1][10].z = 70.0f;
    give_ball(&g, 0, 9);
    ga_ai_update_shared(&g, NULL, DT);
    check(g.players[0][8].x != 12.0f || g.players[0][8].z != 12.0f,
          "CPU-selected home shirt still receives intent");
    check(g.players[1][10].x != 18.0f || g.players[1][10].z != 70.0f,
          "CPU-selected away shirt still receives intent");
}

/* Repeated direct adapter calls must not inherit planner marks from a previous
 * game. In particular, a CPU-selected shirt is AI-controlled and must still
 * receive intent after game_init, without an intervening full CPU planner tick. */
static void test_adapter_fresh_game_reset(const AiMlModel *model, AiMlMode mode)
{
    GameState g;
    int repetition;

    for (repetition = 0; repetition < 3; repetition++) {
        char label[128];
        int home_moved, away_moved;

        /* Prime the file-scope planner marks through the direct adapter path. */
        arm(&g, model, mode);
        g.human_team[0] = 1;
        g.human_team[1] = 1;
        g.selected_player = 8;
        g.team_selected[0] = 8;
        g.team_selected[1] = 8;
        park(&g);
        g.players[0][8].x = 65.0f; g.players[0][8].z = 30.0f;
        g.players[1][8].x = 65.0f; g.players[1][8].z = 30.0f;
        g.players[0][9].x = 80.0f; g.players[0][9].z = 42.0f;
        give_ball(&g, 0, 9);
        g.players[0][4].x = 12.0f; g.players[0][4].z = 12.0f;
        g.players[1][4].x = 18.0f; g.players[1][4].z = 70.0f;
        ga_ai_update_shared(&g, NULL, DT);
        check(game_ai_handled(&g, 1, 10),
              "fresh-game prime marks the away shirt");

        /* Reinitialize directly; no full CPU tick clears the planner state. */
        arm(&g, model, mode);
        g.human_team[0] = 0;
        g.human_team[1] = 0;
        g.selected_player = 8;
        g.team_selected[0] = 8;
        g.team_selected[1] = 10;
        park(&g);
        g.players[0][8].x = 12.0f; g.players[0][8].z = 12.0f;
        g.players[1][10].x = 18.0f; g.players[1][10].z = 70.0f;
        give_ball(&g, 0, 9);
        ga_ai_update_shared(&g, NULL, DT);
        home_moved = g.players[0][8].x != 12.0f || g.players[0][8].z != 12.0f;
        away_moved = g.players[1][10].x != 18.0f || g.players[1][10].z != 70.0f;
        snprintf(label, sizeof label,
                 "CPU-selected home shirt receives intent after fresh game (mode %d repetition %d)",
                 (int)mode, repetition);
        check(home_moved, label);
        snprintf(label, sizeof label,
                 "CPU-selected away shirt receives intent after fresh game (mode %d repetition %d)",
                 (int)mode, repetition);
        check(away_moved, label);
    }
}

static int script(GameState *g, int team, uint32_t *hashes, int *nh)
{
    float x, z, fx, fz, mv;
    float lx, lz, lfx, lfz, lmv;
    int n, step;
    const int first = 8, second = 11;
    int before = fails;

    select_shirt(g, team, first);
    shirt(g, team, first)->x = 70.0f;
    shirt(g, team, first)->z = 42.0f;
    shirt(g, team, first)->facing_x = 1.0f;
    shirt(g, team, first)->facing_z = 0.0f;
    shirt(g, team, first)->movement = 0.0f;
    shirt(g, team, second)->x = 52.0f;
    shirt(g, team, second)->z = 36.0f;
    shirt(g, team, second)->facing_x = 1.0f;
    shirt(g, team, second)->facing_z = 0.0f;
    shirt(g, team, second)->movement = 0.0f;
    give_ball(g, 1 - team, 14);

    snap(shirt(g, team, first), &x, &z, &fx, &fz, &mv);
    for (step = 0; step < 6; step++) {
        predict_stick(&x, &z, &fx, &fz, &mv, 1.0f, 0.0f, 0, 0);
        tick_team(g, team, 1.0f, 0.0f);
        if (hashes) hashes[(*nh)++] = game_state_hash(g);
        if (controlled_idx(g, team) != first) {
            check(0, "selection held during the opening run");
            return 0;
        }
        check_pose(shirt(g, team, first), x, z, fx, fz, mv, "opening stick");
        if (fails != before) return 0;
    }

    /* Hand the stick to another shirt. The old shirt must leave the stick. */
    snap(shirt(g, team, first), &lx, &lz, &lfx, &lfz, &lmv);
    for (n = 0; n < 6; n++) predict_stick(&lx, &lz, &lfx, &lfz, &lmv, 1.0f, 0.0f, 0, 0);
    select_shirt(g, team, second);
    snap(shirt(g, team, second), &x, &z, &fx, &fz, &mv);
    for (step = 0; step < 6; step++) {
        predict_stick(&x, &z, &fx, &fz, &mv, 1.0f, 0.0f, 0, 0);
        tick_team(g, team, 1.0f, 0.0f);
        if (hashes) hashes[(*nh)++] = game_state_hash(g);
        check_pose(shirt(g, team, second), x, z, fx, fz, mv, "stick after player switch");
        if (fails != before) return 0;
    }
    check(shirt(g, team, first)->x != lx || shirt(g, team, first)->z != lz,
          "previous shirt left the stick after the switch");

    /* Win the ball: carry scale, not the AI run speed. */
    give_ball(g, team, second);
    for (step = 0; step < 6; step++) {
        predict_stick(&x, &z, &fx, &fz, &mv, 1.0f, 0.0f, 1, 0);
        tick_team(g, team, 1.0f, 0.0f);
        if (hashes) hashes[(*nh)++] = game_state_hash(g);
        check_pose(shirt(g, team, second), x, z, fx, fz, mv, "stick after winning possession");
        if (fails != before) return 0;
    }

    /* Lose it: full run speed again, still the stick. */
    give_ball(g, 1 - team, 14);
    for (step = 0; step < 6; step++) {
        predict_stick(&x, &z, &fx, &fz, &mv, 1.0f, 0.0f, 0, 0);
        tick_team(g, team, 1.0f, 0.0f);
        if (hashes) hashes[(*nh)++] = game_state_hash(g);
        check_pose(shirt(g, team, second), x, z, fx, fz, mv, "stick after losing possession");
        if (fails != before) return 0;
    }

    /* Restart: aim only, then the stick resumes at carry speed. */
    give_ball(g, team, second);
    g->restart_pending = 1;
    g->restart_type = GAME_RESTART_FREE;
    g->restart_time = 0.1f;
    g->card_time = 0.0f;
    for (step = 0; step < 4; step++) {
        predict_stick(&x, &z, &fx, &fz, &mv, 1.0f, 0.0f, 1, 1);
        tick_team(g, team, 1.0f, 0.0f);
        if (hashes) hashes[(*nh)++] = game_state_hash(g);
        check_pose(shirt(g, team, second), x, z, fx, fz, mv, "set piece aims without moving");
        if (fails != before) return 0;
    }
    g->restart_pending = 0;
    g->restart_type = GAME_RESTART_NONE;
    for (step = 0; step < 4; step++) {
        predict_stick(&x, &z, &fx, &fz, &mv, 1.0f, 0.0f, 1, 0);
        tick_team(g, team, 1.0f, 0.0f);
        if (hashes) hashes[(*nh)++] = game_state_hash(g);
        check_pose(shirt(g, team, second), x, z, fx, fz, mv, "stick resumes after the set piece");
        if (fails != before) return 0;
    }
    return 1;
}

static void test_script(const AiMlModel *model, AiMlMode mode, int team)
{
    GameState g;
    arm(&g, model, mode);
    park(&g);
    script(&g, team, NULL, NULL);
}

static void test_script_hashes(const AiMlModel *model, AiMlMode mode, int team)
{
    enum { MAXH = 64 };
    uint32_t a[MAXH], b[MAXH];
    int na = 0, nb = 0, i;
    GameState g;
    arm(&g, model, mode);
    park(&g);
    if (!script(&g, team, a, &na)) return;
    arm(&g, model, mode);
    park(&g);
    if (!script(&g, team, b, &nb)) return;
    check(na == nb && na > 0, "hash stream length");
    for (i = 0; i < na && i < nb; i++) {
        if (a[i] != b[i]) {
            printf("FAIL: script hash diverged at tick %d mode %d team %d\n", i, (int)mode, team);
            fails++;
            return;
        }
    }
}

int main(void)
{
    AiMlModel model;
    AiMlMode modes[3] = { AI_ML_MODE_RULE, AI_ML_MODE_LEARNED, AI_ML_MODE_HYBRID };
    int m, poss, team;
    int loaded = ai_ml_load("../shared/sports_core/models/tactical_v1.aai", &model);

    check(loaded, "tactical_v1.aai loads");
    if (!loaded) {
        printf("human_control_tests: model missing\n");
        return 1;
    }
    for (m = 0; m < 3; m++) {
        for (poss = 0; poss < 2; poss++)
            test_idle_issue(&model, modes[m], poss);
        test_adapter_ownership(&model, modes[m]);
        test_adapter_fresh_game_reset(&model, modes[m]);
        for (team = 0; team < 2; team++) {
            test_script(&model, modes[m], team);
            test_script_hashes(&model, modes[m], team);
        }
    }
    ga_ai_matcher(NULL, AI_ML_MODE_RULE);
    if (fails) {
        printf("human_control_tests: %d failures\n", fails);
        return 1;
    }
    printf("human_control_tests: all ok\n");
    return 0;
}
