#ifndef SHARED_GAA_SYMMETRY_GATE_H
#define SHARED_GAA_SYMMETRY_GATE_H

/*
 * Home/away and left/right symmetry gate for Gaelic and Hurling (#823).
 * Included from each sport's core_tests.c after game.h.
 *
 * GAA_SYMMETRY_GAELIC is 1 for Gaelic (wind, two-pointers, ai intent, tumble).
 * GAA_SYMMETRY_NAME is the sport label printed on failure.
 */

#include "symmetry.h"

#include <stdio.h>
#include <string.h>

#ifndef GAA_SYMMETRY_GAELIC
#define GAA_SYMMETRY_GAELIC 0
#endif
#ifndef GAA_SYMMETRY_NAME
#define GAA_SYMMETRY_NAME "gaa"
#endif

typedef struct SymCfg {
    int seeds;
    int ticks;
    float eps;
    float curve;
    float power;
    float wind_x;
    float wind_z;
    float loose_x;
    float loose_z;
} SymCfg;

static int sym_fail(const char *what, int tick, const char *field, double av, double bv)
{
    printf("%s symmetry FAIL %s tick %d field %s a=%.6g b=%.6g\n",
           GAA_SYMMETRY_NAME, what, tick, field, av, bv);
    fflush(stdout);
    return 0;
}

static int sym_eqi(const char *what, int tick, const char *field, int av, int bv)
{
    if (av == bv) return 1;
    return sym_fail(what, tick, field, (double)av, (double)bv);
}

static int sym_eqf(const char *what, int tick, const char *field, float av, float bv, float eps)
{
    if (sports_sym_near(av, bv, eps)) return 1;
    return sym_fail(what, tick, field, (double)av, (double)bv);
}

static int sym_load(SymCfg *c)
{
    static const char *paths[] = {
        "../shared/sports_core/contracts/symmetry_fixtures.txt",
        "shared/sports_core/contracts/symmetry_fixtures.txt",
        NULL
    };
    FILE *f = NULL;
    char line[160];
    int i;
    c->seeds = 200;
    c->ticks = 90;
    c->eps = 0.001f;
    c->curve = 0.8f;
    c->power = 0.75f;
    c->wind_x = 3.5f;
    c->wind_z = -2.25f;
    c->loose_x = 62.0f;
    c->loose_z = 30.0f;
    for (i = 0; paths[i] != NULL; i++) {
        f = fopen(paths[i], "r");
        if (f) break;
    }
    if (!f) {
        printf("%s symmetry FAIL fixtures missing\n", GAA_SYMMETRY_NAME);
        return 0;
    }
    while (fgets(line, (int)sizeof line, f)) {
        char key[64];
        float v;
        if (line[0] == '#' || line[0] == '\n' || line[0] == '\r') continue;
        if (sscanf(line, "%63[^=]=%f", key, &v) != 2) continue;
        if (strcmp(key, "seeds") == 0) c->seeds = (int)v;
        else if (strcmp(key, "ticks") == 0) c->ticks = (int)v;
        else if (strcmp(key, "eps") == 0) c->eps = v;
        else if (strcmp(key, "curve") == 0) c->curve = v;
        else if (strcmp(key, "power") == 0) c->power = v;
        else if (strcmp(key, "wind_x") == 0) c->wind_x = v;
        else if (strcmp(key, "wind_z") == 0) c->wind_z = v;
        else if (strcmp(key, "loose_x") == 0) c->loose_x = v;
        else if (strcmp(key, "loose_z") == 0) c->loose_z = v;
    }
    fclose(f);
    if (c->seeds < 1 || c->ticks < 1) return 0;
    return 1;
}

/* Formation wings are stored as index pairs (1 with 3, 4 with 6, ...).
 * A left/right reflection relabels a player onto the wing they now occupy. */
static int sym_wing_index(int idx)
{
    static const int pair[GAME_TEAM_SIZE] = {
        0, 3, 2, 1, 6, 5, 4, 8, 7, 11, 10, 9, 14, 13, 12
    };
    if (idx < 0 || idx >= GAME_TEAM_SIZE) return idx;
    return pair[idx];
}

static void sym_permute_wings(GamePlayer *team)
{
    int i, seen[GAME_TEAM_SIZE];
    memset(seen, 0, sizeof seen);
    for (i = 0; i < GAME_TEAM_SIZE; i++) {
        int j = sym_wing_index(i);
        GamePlayer tmp;
        if (seen[i] || j == i) {
            seen[i] = 1;
            continue;
        }
        tmp = team[i];
        team[i] = team[j];
        team[j] = tmp;
        seen[i] = seen[j] = 1;
    }
}

static void sym_permute_stat_row(int *row)
{
    int i, seen[GAME_TEAM_SIZE];
    memset(seen, 0, sizeof seen);
    for (i = 0; i < GAME_TEAM_SIZE; i++) {
        int j = sym_wing_index(i);
        int tmp;
        if (seen[i] || j == i) {
            seen[i] = 1;
            continue;
        }
        tmp = row[i];
        row[i] = row[j];
        row[j] = tmp;
        seen[i] = seen[j] = 1;
    }
}

static void sym_swap_side(int *s)
{
    if (*s == 0) *s = 1;
    else if (*s == 1) *s = 0;
}

static void sym_swap2(int *a)
{
    int t = a[0];
    a[0] = a[1];
    a[1] = t;
}

static void sym_swap2f(float *a)
{
    float t = a[0];
    a[0] = a[1];
    a[1] = t;
}

static void sym_swap_rows_i(int *row0, int *row1, int n)
{
    int i;
    for (i = 0; i < n; i++) {
        int t = row0[i];
        row0[i] = row1[i];
        row1[i] = t;
    }
}

static void sym_reflect_player(GamePlayer *p, int lateral)
{
    if (!lateral) {
        p->x = sports_sym_reflect_x(GAME_PITCH_LENGTH, p->x);
        p->facing_x = -p->facing_x;
        p->release_dx = -p->release_dx;
    } else {
        p->release_curve = -p->release_curve;
    }
    p->z = sports_sym_reflect_z(GAME_PITCH_WIDTH, p->z);
    p->facing_z = -p->facing_z;
    p->release_dz = -p->release_dz;
}

/* Turn `g` into the reflected match. */
static void sym_apply(GameState *g, int lateral)
{
    int t, i;
    if (!lateral) {
        GamePlayer tmp[GAME_TEAM_SIZE];
        memcpy(tmp, g->players[0], sizeof tmp);
        memcpy(g->players[0], g->players[1], sizeof tmp);
        memcpy(g->players[1], tmp, sizeof tmp);
        sym_swap2(g->team_goals);
        sym_swap2(g->team_points);
        sym_swap2(g->subs_used);
        sym_swap2(g->blood_subs_used);
        sym_swap2(g->tactical_shape);
        sym_swap2(g->team_tackle_plan);
        sym_swap2(g->cpu_wides);
        sym_swap2f(g->team_possession_time);
        sym_swap2f(g->team_tackle_time);
        sym_swap_rows_i(g->cards_given[0], g->cards_given[1], 4);
        sym_swap_rows_i(g->player_goals[0], g->player_goals[1], GAME_TEAM_SIZE);
        sym_swap_rows_i(g->player_points[0], g->player_points[1], GAME_TEAM_SIZE);
        sym_swap_rows_i(g->blood_sub_active[0], g->blood_sub_active[1], GAME_TEAM_SIZE);
        sym_swap_rows_i(g->sub_generation[0], g->sub_generation[1], GAME_TEAM_SIZE);
        sym_swap2(g->shootout_score);
        sym_swap2(g->shootout_kicks);
        sym_swap_side(&g->shootout_turn);
        {
            int s0 = g->team_selected[0];
            int h0 = g->human_team[0];
            g->team_selected[0] = g->team_selected[1];
            g->team_selected[1] = s0;
            g->selected_player = g->team_selected[0];
            g->human_team[0] = g->human_team[1];
            g->human_team[1] = h0;
        }
        sym_swap_side(&g->ball_team);
        sym_swap_side(&g->last_touch_team);
        sym_swap_side(&g->kickout_team);
        sym_swap_side(&g->pickup_team);
        sym_swap_side(&g->last_release_team);
        sym_swap_side(&g->prev_ball_team);
        sym_swap_side(&g->event_team);
        sym_swap_side(&g->card_team);
        sym_swap_side(&g->advantage_team);
        sym_swap_side(&g->square_ball_team);
        g->ball.x = sports_sym_reflect_x(GAME_PITCH_LENGTH, g->ball.x);
        g->ball.velocity_x = -g->ball.velocity_x;
        g->player_x = sports_sym_reflect_x(GAME_PITCH_LENGTH, g->player_x);
        g->facing_x = -g->facing_x;
        g->referee.x = sports_sym_reflect_x(GAME_PITCH_LENGTH, g->referee.x);
        g->referee.facing_x = -g->referee.facing_x;
        g->referee.signal_dir = -g->referee.signal_dir;
        g->advantage_x = sports_sym_reflect_x(GAME_PITCH_LENGTH, g->advantage_x);
#if GAA_SYMMETRY_GAELIC
        sym_swap2(g->team_two_pointers);
        sym_swap_rows_i(g->player_two_pointers[0], g->player_two_pointers[1], GAME_TEAM_SIZE);
        g->kick_origin_x = sports_sym_reflect_x(GAME_PITCH_LENGTH, g->kick_origin_x);
        g->kick_origin_z = sports_sym_reflect_z(GAME_PITCH_WIDTH, g->kick_origin_z);
        g->wind_x = -g->wind_x;
        g->wind_z = -g->wind_z;
        g->goals = g->team_goals[0];
        g->points = g->team_points[0];
#endif
    } else {
        int s;
        sym_permute_wings(g->players[0]);
        sym_permute_wings(g->players[1]);
        for (s = 0; s < 2; s++) {
            sym_permute_stat_row(g->player_goals[s]);
            sym_permute_stat_row(g->player_points[s]);
            sym_permute_stat_row(g->blood_sub_active[s]);
            sym_permute_stat_row(g->sub_generation[s]);
#if GAA_SYMMETRY_GAELIC
            sym_permute_stat_row(g->player_two_pointers[s]);
#endif
        }
        g->ball_player = sym_wing_index(g->ball_player);
        g->selected_player = sym_wing_index(g->selected_player);
        g->team_selected[0] = sym_wing_index(g->team_selected[0]);
        g->team_selected[1] = sym_wing_index(g->team_selected[1]);
        g->pickup_player = sym_wing_index(g->pickup_player);
        g->last_release_player = sym_wing_index(g->last_release_player);
        g->prev_ball_player = sym_wing_index(g->prev_ball_player);
        g->card_player = sym_wing_index(g->card_player);
        g->assist_target = sym_wing_index(g->assist_target);
        g->ball.curve = -g->ball.curve;
#if GAA_SYMMETRY_GAELIC
        g->wind_z = -g->wind_z;
        g->kick_origin_z = sports_sym_reflect_z(GAME_PITCH_WIDTH, g->kick_origin_z);
#endif
    }
    for (t = 0; t < 2; t++)
        for (i = 0; i < GAME_TEAM_SIZE; i++)
            sym_reflect_player(&g->players[t][i], lateral);
    g->ball.z = sports_sym_reflect_z(GAME_PITCH_WIDTH, g->ball.z);
    g->ball.velocity_z = -g->ball.velocity_z;
    g->player_z = sports_sym_reflect_z(GAME_PITCH_WIDTH, g->player_z);
    g->facing_z = -g->facing_z;
    g->referee.z = sports_sym_reflect_z(GAME_PITCH_WIDTH, g->referee.z);
    g->referee.facing_z = -g->referee.facing_z;
    g->advantage_z = sports_sym_reflect_z(GAME_PITCH_WIDTH, g->advantage_z);
    g->keeper_guess = -g->keeper_guess;
}

static int sym_cmp_player(const GamePlayer *a, const GamePlayer *b, int t, int i,
                          const char *what, int tick, float eps)
{
    char field[64];
    snprintf(field, sizeof field, "players[%d][%d].x", t, i);
    if (!sym_eqf(what, tick, field, a->x, b->x, eps)) return 0;
    snprintf(field, sizeof field, "players[%d][%d].z", t, i);
    if (!sym_eqf(what, tick, field, a->z, b->z, eps)) return 0;
    snprintf(field, sizeof field, "players[%d][%d].facing_x", t, i);
    if (!sym_eqf(what, tick, field, a->facing_x, b->facing_x, eps)) return 0;
    snprintf(field, sizeof field, "players[%d][%d].facing_z", t, i);
    if (!sym_eqf(what, tick, field, a->facing_z, b->facing_z, eps)) return 0;
    snprintf(field, sizeof field, "players[%d][%d].action", t, i);
    if (!sym_eqi(what, tick, field, a->action, b->action)) return 0;
    snprintf(field, sizeof field, "players[%d][%d].action_time", t, i);
    /* One fixed step: a crossing test can fall on either side of a float threshold. */
    if (!sym_eqf(what, tick, field, a->action_time, b->action_time, 1.5f / 60.0f)) return 0;
    snprintf(field, sizeof field, "players[%d][%d].movement", t, i);
    if (!sym_eqf(what, tick, field, a->movement, b->movement, eps)) return 0;
    snprintf(field, sizeof field, "players[%d][%d].off", t, i);
    if (!sym_eqi(what, tick, field, a->off, b->off)) return 0;
    snprintf(field, sizeof field, "players[%d][%d].fouls", t, i);
    if (!sym_eqi(what, tick, field, a->fouls_committed, b->fouls_committed)) return 0;
#if GAA_SYMMETRY_GAELIC
    snprintf(field, sizeof field, "players[%d][%d].ai_intent", t, i);
    if (!sym_eqi(what, tick, field, a->ai_intent, b->ai_intent)) return 0;
    if ((a->ai_reason == NULL) != (b->ai_reason == NULL) ||
        (a->ai_reason && b->ai_reason && strcmp(a->ai_reason, b->ai_reason) != 0)) {
        printf("%s symmetry FAIL %s tick %d field players[%d][%d].ai_reason\n",
               GAA_SYMMETRY_NAME, what, tick, t, i);
        return 0;
    }
#endif
    return 1;
}

static int sym_cmp(const GameState *a, const GameState *b, const char *what, int tick, float eps)
{
    int t, i, fouls_a, fouls_b;
    if (!sym_eqi(what, tick, "ball_team", a->ball_team, b->ball_team)) return 0;
    if (!sym_eqi(what, tick, "ball_player", a->ball_player, b->ball_player)) return 0;
    if (!sym_eqi(what, tick, "event", (int)a->event, (int)b->event)) return 0;
    if (!sym_eqi(what, tick, "event_team", a->event_team, b->event_team)) return 0;
    if (!sym_eqi(what, tick, "team_goals[0]", a->team_goals[0], b->team_goals[0])) return 0;
    if (!sym_eqi(what, tick, "team_goals[1]", a->team_goals[1], b->team_goals[1])) return 0;
    if (!sym_eqi(what, tick, "team_points[0]", a->team_points[0], b->team_points[0])) return 0;
    if (!sym_eqi(what, tick, "team_points[1]", a->team_points[1], b->team_points[1])) return 0;
    if (!sym_eqi(what, tick, "restart_pending", a->restart_pending, b->restart_pending)) return 0;
    if (!sym_eqi(what, tick, "restart_type", a->restart_type, b->restart_type)) return 0;
    if (!sym_eqi(what, tick, "steps_carried", a->steps_carried, b->steps_carried)) return 0;
    if (!sym_eqi(what, tick, "rng", (int)a->rng, (int)b->rng)) return 0;
    if (!sym_eqi(what, tick, "keeper_guess", a->keeper_guess, b->keeper_guess)) return 0;
    if (!sym_eqf(what, tick, "ball.x", a->ball.x, b->ball.x, eps)) return 0;
    if (!sym_eqf(what, tick, "ball.z", a->ball.z, b->ball.z, eps)) return 0;
    if (!sym_eqf(what, tick, "ball.height", a->ball.height, b->ball.height, eps)) return 0;
    if (!sym_eqf(what, tick, "ball.vx", a->ball.velocity_x, b->ball.velocity_x, eps)) return 0;
    if (!sym_eqf(what, tick, "ball.vz", a->ball.velocity_z, b->ball.velocity_z, eps)) return 0;
    if (!sym_eqf(what, tick, "ball.vy", a->ball.velocity_y, b->ball.velocity_y, eps)) return 0;
    if (!sym_eqf(what, tick, "ball.curve", a->ball.curve, b->ball.curve, eps)) return 0;
    if (!sym_eqi(what, tick, "ball.in_flight", a->ball.in_flight, b->ball.in_flight)) return 0;
    if (!sym_eqf(what, tick, "referee.x", a->referee.x, b->referee.x, eps)) return 0;
    if (!sym_eqf(what, tick, "referee.z", a->referee.z, b->referee.z, eps)) return 0;
    if (!sym_eqf(what, tick, "referee.signal_dir", a->referee.signal_dir, b->referee.signal_dir, eps)) return 0;
    if (!sym_eqi(what, tick, "referee.signal", a->referee.signal, b->referee.signal)) return 0;
    if (!sym_eqf(what, tick, "team_possession_time[0]", a->team_possession_time[0], b->team_possession_time[0], eps)) return 0;
    if (!sym_eqf(what, tick, "team_possession_time[1]", a->team_possession_time[1], b->team_possession_time[1], eps)) return 0;
#if GAA_SYMMETRY_GAELIC
    if (!sym_eqi(what, tick, "team_two_pointers[0]", a->team_two_pointers[0], b->team_two_pointers[0])) return 0;
    if (!sym_eqi(what, tick, "team_two_pointers[1]", a->team_two_pointers[1], b->team_two_pointers[1])) return 0;
    if (!sym_eqf(what, tick, "wind_x", a->wind_x, b->wind_x, eps)) return 0;
    if (!sym_eqf(what, tick, "wind_z", a->wind_z, b->wind_z, eps)) return 0;
#else
    if (!sym_eqi(what, tick, "ball_on_hurley", a->ball_on_hurley, b->ball_on_hurley)) return 0;
#endif
    fouls_a = 0;
    fouls_b = 0;
    for (t = 0; t < 2; t++) {
        for (i = 0; i < GAME_TEAM_SIZE; i++) {
            if (!sym_cmp_player(&a->players[t][i], &b->players[t][i], t, i, what, tick, eps))
                return 0;
            fouls_a += a->players[t][i].fouls_committed;
            fouls_b += b->players[t][i].fouls_committed;
        }
    }
    if (!sym_eqi(what, tick, "fouls", fouls_a, fouls_b)) return 0;
    return 1;
}

static int sym_match(const GameState *raw, const GameState *other, int lateral,
                     const char *what, int tick, float eps)
{
    GameState mirrored = *raw;
    sym_apply(&mirrored, lateral);
    return sym_cmp(&mirrored, other, what, tick, eps);
}

static void sym_cpu(GameState *g)
{
    g->tactical_ai = 1;
    g->ai_support = 1;
    g->selected_player = -1;
    g->team_selected[0] = -1;
    g->team_selected[1] = -1;
    g->human_team[0] = 0;
    g->human_team[1] = 0;
    g->assist_target = -1;
    g->dissent_chance = 0.0f;
    g->use_role_profiles = 0;
    g->auto_subs_enabled = 0;
#if GAA_SYMMETRY_GAELIC
    g->enforce_three_v_three = 0;
    g->wind_enabled = 0;
    g->wind_x = 0.0f;
    g->wind_z = 0.0f;
    g->solo_rhythm = 0;
#endif
}

static void sym_step(GameState *g, const GameInput *home, const GameInput *away)
{
    game_update_two(g, home, away, 1.0f / 60.0f);
}

static int sym_play(GameState *a, int lateral, const GameInput *home, const GameInput *away,
                    int ticks, const char *what, float eps)
{
    GameState b = *a;
    GameInput home_b, away_b;
    const GameInput *hb = NULL;
    const GameInput *ab = NULL;
    int tick;
    sym_apply(&b, lateral);
    if (home) {
        home_b = *home;
        if (!lateral) {
            home_b.move_x = -home_b.move_x;
            home_b.curve = home_b.curve;
        } else {
            home_b.curve = -home_b.curve;
        }
        home_b.move_z = -home_b.move_z;
    }
    if (away) {
        away_b = *away;
        if (!lateral) away_b.move_x = -away_b.move_x;
        else away_b.curve = -away_b.curve;
        away_b.move_z = -away_b.move_z;
    }
    if (!lateral) {
        /* The home human becomes the away human after the half-turn. */
        if (away) hb = &away_b;
        if (home) ab = &home_b;
    } else {
        if (home) hb = &home_b;
        if (away) ab = &away_b;
    }
    for (tick = 0; tick < ticks; tick++) {
        sym_step(a, home, away);
        sym_step(&b, hb, ab);
        if (!sym_match(a, &b, lateral, what, tick, eps)) return 0;
    }
    printf("%s symmetry %-8s %-18s %d ticks\n",
           GAA_SYMMETRY_NAME, lateral ? "lateral" : "home/away", what, ticks);
    return 1;
}

static int sym_players_are_mirrors(const GameState *g, const char *what)
{
    int i;
    for (i = 0; i < GAME_TEAM_SIZE; i++) {
        float x = sports_sym_reflect_x(GAME_PITCH_LENGTH, g->players[0][i].x);
        float z = sports_sym_reflect_z(GAME_PITCH_WIDTH, g->players[0][i].z);
        char field[64];
        snprintf(field, sizeof field, "spawn[%d].x", i);
        if (!sym_eqf(what, -1, field, g->players[1][i].x, x, 1e-3f)) return 0;
        snprintf(field, sizeof field, "spawn[%d].z", i);
        if (!sym_eqf(what, -1, field, g->players[1][i].z, z, 1e-3f)) return 0;
        snprintf(field, sizeof field, "spawn[%d].facing_x", i);
        if (!sym_eqf(what, -1, field, g->players[1][i].facing_x, -g->players[0][i].facing_x, 1e-3f))
            return 0;
    }
    return 1;
}

static void arm_loose(GameState *g, const SymCfg *c)
{
    game_init(g);
    sym_cpu(g);
    g->ball_team = -1;
    g->ball_player = -1;
    g->has_ball = 0;
    g->last_touch_team = 0;
    g->ball.x = c->loose_x;
    g->ball.z = c->loose_z;
    g->ball.height = 2.4f;
    g->ball.velocity_x = 8.0f;
    g->ball.velocity_z = 3.0f;
    g->ball.velocity_y = 5.0f;
    g->ball.in_flight = 1;
    g->ball.curve = 0.0f;
}

static void arm_throw_in(GameState *g)
{
    game_init(g);
    game_start_half(g, 1);
    sym_cpu(g);
    g->rng = 1000u;
}

static void arm_kickout(GameState *g)
{
    game_init(g);
    sym_cpu(g);
    g->restart_pending = 1;
    g->restart_type = GAME_RESTART_KICKOUT;
    g->restart_time = 0.75f;
    g->kickout_in_progress = 1;
    g->kickout_team = 0;
    g->kickout_plan = 2;
    g->press_height = 1;
    /* Crowd the low short pocket and the low wing so the restart takes the
     * open side. A centred tie has no reflection-invariant wing. */
#if GAA_SYMMETRY_GAELIC
    g->players[1][4].x = 45.0f;
#else
    g->players[1][4].x = 31.0f;      /* hurling's short puck-out goes to a corner-back 30 m out */
#endif
    g->players[1][4].z = 12.0f;
    g->players[1][6].x = 58.0f;
    g->players[1][6].z = 12.5f;
    g->ball_team = 0;
    g->ball_player = 0;
    g->players[0][0].x = GAME_KICKOUT_LINE;
    g->players[0][0].z = GAME_PITCH_WIDTH * 0.5f;
    g->players[0][0].facing_x = 1.0f;
    g->players[0][0].facing_z = 0.0f;
    g->ball.x = g->players[0][0].x;
    g->ball.z = g->players[0][0].z;
    g->ball.height = 0.4f;
    g->ball.in_flight = 0;
    g->ball.velocity_x = g->ball.velocity_z = g->ball.velocity_y = 0.0f;
    g->has_ball = 0;
}

static void arm_restart(GameState *g, int kind, int player, float x, float z)
{
    game_init(g);
    sym_cpu(g);
    g->restart_pending = 1;
    g->restart_type = kind;
    g->restart_time = 0.75f;
    g->ball_team = 0;
    g->ball_player = player;
    g->players[0][player].x = x;
    g->players[0][player].z = z;
    g->players[0][player].facing_x = 1.0f;
    g->players[0][player].facing_z = 0.0f;
    g->ball.x = x;
    g->ball.z = z;
    g->ball.height = kind == GAME_RESTART_PENALTY ? GAME_BALL_REST : 1.05f;
    g->ball.in_flight = 0;
    g->ball.velocity_x = g->ball.velocity_z = g->ball.velocity_y = 0.0f;
    g->has_ball = 0;
    if (kind == GAME_RESTART_PENALTY) {
        g->penalty_active = 1;
        g->keeper_guess = 1;
        g->players[1][0].x = GAME_PITCH_LENGTH;
        g->players[1][0].z = GAME_PITCH_WIDTH * 0.5f;
    }
}

static void arm_score(GameState *g, float z)
{
    game_init(g);
    sym_cpu(g);
    g->ball_team = -1;
    g->ball_player = -1;
    g->has_ball = 0;
    g->last_touch_team = 0;
    g->ball.x = GAME_PITCH_LENGTH - 0.2f;
    g->ball.z = z;
    g->ball.height = 3.2f;
    g->ball.velocity_x = 12.0f;
    g->ball.velocity_y = 0.4f;
    g->ball.velocity_z = 0.0f;
    g->ball.in_flight = 1;
#if GAA_SYMMETRY_GAELIC
    g->kick_clean = 0;
#endif
}

static void arm_wind(GameState *g, const SymCfg *c)
{
    game_init(g);
    sym_cpu(g);
    g->ball_team = -1;
    g->ball_player = -1;
    g->has_ball = 0;
    g->ball.x = 70.0f;
    g->ball.z = 36.0f;
    g->ball.height = 8.0f;
    g->ball.velocity_x = 14.0f;
    g->ball.velocity_z = 1.5f;
    g->ball.velocity_y = 2.0f;
    g->ball.in_flight = 1;
#if GAA_SYMMETRY_GAELIC
    g->wind_enabled = 1;
    g->wind_x = c->wind_x;
    g->wind_z = c->wind_z;
#else
    (void)c;
#endif
}

static void arm_kick_hand(GameState *g, const SymCfg *c, int solo)
{
    game_init(g);
    sym_cpu(g);
    g->pass_assist_mode = 2;
    g->selected_player = 9;
    g->team_selected[0] = 9;
    g->human_team[0] = 1;
    g->ball_team = 0;
    g->ball_player = 9;
    g->players[0][9].x = 48.0f;
    g->players[0][9].z = c->loose_z;
    g->players[0][9].facing_x = 1.0f;
    g->players[0][9].facing_z = 0.0f;
    g->players[0][9].action = GAME_ACT_NONE;
    g->ball.x = g->players[0][9].x;
    g->ball.z = g->players[0][9].z;
    g->ball.height = 1.05f;
    g->ball.in_flight = 0;
    (void)solo;
}

static int sym_handedness(const SymCfg *c, int solo, const char *what)
{
    GameState a, b;
    GameInput in_a, in_b;
    int tick, saw = 0;
    memset(&in_a, 0, sizeof in_a);
    memset(&in_b, 0, sizeof in_b);
    in_a.power = in_b.power = c->power;
    if (solo) {
        in_a.solo = in_b.solo = 1;
    } else {
        in_a.kick = in_b.kick = 1;
        in_a.curve = c->curve;
        in_b.curve = -c->curve;
    }
    arm_kick_hand(&a, c, solo);
    b = a;
    sym_apply(&b, 1);
    for (tick = 0; tick < 50; tick++) {
        int before = a.ball.in_flight;
        sym_step(&a, &in_a, NULL);
        sym_step(&b, &in_b, NULL);
        if (!sym_match(&a, &b, 1, what, tick, c->eps)) return 0;
        if (!solo && !before && a.ball.in_flight) saw = 1;
        if (solo && a.event == GAME_EVENT_SOLOED) saw = 1;
        in_a.kick = in_b.kick = 0;
        in_a.solo = in_b.solo = 0;
    }
    if (!saw) {
        printf("%s symmetry FAIL %s tick -1 field release (no contact)\n",
               GAA_SYMMETRY_NAME, what);
        return 0;
    }
    printf("%s symmetry %-8s %-18s release matched\n",
           GAA_SYMMETRY_NAME, "lateral", what);
    return 1;
}

static int sym_abs(int v)
{
    return v < 0 ? -v : v;
}

static int sym_team_fouls(const GameState *g, int team)
{
    int i, n = 0;
    for (i = 0; i < GAME_TEAM_SIZE; i++) n += g->players[team][i].fouls_committed;
    return n;
}

/*
 * 200 throw-ins, each played and then played as its half-turn.
 * Open play diverges once a one-ulp contest picks a different body, so the
 * gate is the paired bias, not a bit-exact trace. Mean |home minus mirrored
 * away| must stay inside the tolerances below. The worst seed is printed.
 */
static int sym_gate(const SymCfg *c)
{
    /* Per 90 ticks: a hard team-index bug shows up as a mean well above this. */
    const float poss_tol = 8.0f;
    const float score_tol = 0.35f;
    const float foul_tol = 0.35f;
    double poss_bias = 0.0, score_bias = 0.0, foul_bias = 0.0;
    int seed, worst = 0, worst_poss = 0;
    for (seed = 0; seed < c->seeds; seed++) {
        GameState a, b;
        int tick, poss_a[2], poss_b[2];
        int d_poss, d_score, d_foul;
        char what[32];
        snprintf(what, sizeof what, "gate-seed-%d", seed);
        game_init(&a);
        game_start_half(&a, 1);
        sym_cpu(&a);
        a.rng = 5000u + (unsigned)seed * 17u;
        b = a;
        sym_apply(&b, 0);
        poss_a[0] = poss_a[1] = poss_b[0] = poss_b[1] = 0;
        for (tick = 0; tick < c->ticks; tick++) {
            sym_step(&a, NULL, NULL);
            sym_step(&b, NULL, NULL);
            if (a.ball_team == 0 || a.ball_team == 1) poss_a[a.ball_team]++;
            if (b.ball_team == 0 || b.ball_team == 1) poss_b[b.ball_team]++;
            (void)what;
        }
        d_poss = sym_abs(poss_a[0] - poss_b[1]) + sym_abs(poss_a[1] - poss_b[0]);
        d_score = sym_abs(game_total_score(&a, 0) - game_total_score(&b, 1)) +
                  sym_abs(game_total_score(&a, 1) - game_total_score(&b, 0));
        d_foul = sym_abs(sym_team_fouls(&a, 0) - sym_team_fouls(&b, 1)) +
                 sym_abs(sym_team_fouls(&a, 1) - sym_team_fouls(&b, 0));
        poss_bias += (double)d_poss;
        score_bias += (double)d_score;
        foul_bias += (double)d_foul;
        if (d_poss > worst_poss) {
            worst_poss = d_poss;
            worst = seed;
        }
    }
    poss_bias /= (double)c->seeds;
    score_bias /= (double)c->seeds;
    foul_bias /= (double)c->seeds;
    printf("%s symmetry gate seeds %d ticks %d mean |poss|=%.2f (tol %.0f) "
           "mean |score|=%.3f (tol %.2f) mean |fouls|=%.3f (tol %.2f) worst seed %d poss %d\n",
           GAA_SYMMETRY_NAME, c->seeds, c->ticks, poss_bias, poss_tol,
           score_bias, score_tol, foul_bias, foul_tol, worst, worst_poss);
    fflush(stdout);
    if (poss_bias > poss_tol || score_bias > score_tol || foul_bias > foul_tol) {
        printf("%s symmetry FAIL gate seed %d metric poss %.2f score %.3f fouls %.3f\n",
               GAA_SYMMETRY_NAME, worst, poss_bias, score_bias, foul_bias);
        fflush(stdout);
        return 0;
    }
    return 1;
}

static void test_sports_symmetry_gate(void)
{
    SymCfg cfg;
    GameState g;
    assert(sym_load(&cfg));
    game_init(&g);
    assert(sym_players_are_mirrors(&g, "spawn"));
    game_init(&g);
    game_start_half(&g, 1);
    assert(sym_players_are_mirrors(&g, "throw-in-spawn"));
    assert(sports_sym_near(g.ball.x, GAME_PITCH_LENGTH * 0.5f, 1e-3f));
    assert(sports_sym_near(g.ball.z, GAME_PITCH_WIDTH * 0.5f, 1e-3f));
    printf("%s symmetry spawn and throw-in placement mirrored\n", GAA_SYMMETRY_NAME);

    arm_loose(&g, &cfg);
    assert(sym_play(&g, 0, NULL, NULL, 40, "loose-contest", cfg.eps));
    arm_loose(&g, &cfg);
    assert(sym_play(&g, 1, NULL, NULL, 40, "loose-contest", cfg.eps));

    arm_throw_in(&g);
    assert(sym_play(&g, 0, NULL, NULL, 50, "throw-in", cfg.eps));
    arm_throw_in(&g);
    assert(sym_play(&g, 1, NULL, NULL, 50, "throw-in", cfg.eps));

    arm_kickout(&g);
    assert(sym_play(&g, 0, NULL, NULL, 40, "kickout", cfg.eps));
    arm_kickout(&g);
    assert(sym_play(&g, 1, NULL, NULL, 40, "kickout", cfg.eps));

    arm_restart(&g, GAME_RESTART_FREE, 10, 100.0f, 28.0f);
    assert(sym_play(&g, 0, NULL, NULL, 40, "free", cfg.eps));
    arm_restart(&g, GAME_RESTART_FREE, 10, 100.0f, 28.0f);
    assert(sym_play(&g, 1, NULL, NULL, 40, "free", cfg.eps));

    arm_restart(&g, GAME_RESTART_SIDELINE, 11, 80.0f, 3.0f);
    assert(sym_play(&g, 0, NULL, NULL, 40, "sideline", cfg.eps));
    arm_restart(&g, GAME_RESTART_SIDELINE, 11, 80.0f, 3.0f);
    assert(sym_play(&g, 1, NULL, NULL, 40, "sideline", cfg.eps));

    arm_restart(&g, GAME_RESTART_PENALTY, 13, GAME_PITCH_LENGTH - GAME_PENALTY_SPOT,
                GAME_PITCH_WIDTH * 0.5f);
    assert(sym_play(&g, 0, NULL, NULL, 45, "penalty", cfg.eps));

    arm_score(&g, GAME_PITCH_WIDTH * 0.5f);
    assert(sym_play(&g, 0, NULL, NULL, 3, "score", cfg.eps));
    arm_score(&g, 30.0f);
    assert(sym_play(&g, 1, NULL, NULL, 1, "score-wide", cfg.eps));

    arm_wind(&g, &cfg);
    assert(sym_play(&g, 0, NULL, NULL, 25, "wind", cfg.eps));
    arm_wind(&g, &cfg);
    assert(sym_play(&g, 1, NULL, NULL, 25, "wind", cfg.eps));

    assert(sym_handedness(&cfg, 0, "kick-hand"));
    assert(sym_handedness(&cfg, 1, "solo-hand"));

    assert(sym_gate(&cfg));
}

#endif
