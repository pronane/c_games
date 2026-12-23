/*
 * tactical_map_camera_tests.c — deterministic tests for the pure tactical map (#1033)
 * and context camera headers. Links the sim lib so the final test can prove
 * calling every pure helper on run A for 3600 ticks never changes run B's sim hash.
 */
#include "tactical_camera.h"
#include "game.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#ifndef TM_PI_F
#define TM_PI_F 3.14159265358979323846f
#endif

static int feq(float a, float b, float eps) { return fabsf(a - b) <= eps; }
static int i_tight_fixture(GameState *g, int team);

static void clear_state(GameState *g)
{
    memset(g, 0, sizeof *g);
    g->ball_team = -1;
    g->ball_player = -1;
    g->ball.x = 70.0f;
    g->ball.z = 42.5f;
    g->ball.height = 0.4f;
    g->restart_type = 0;
    g->event = GAME_EVENT_NONE;
}

/* ---------- 1. map transform ---------- */

static void test_map_transform(void)
{
    float mx, my;
    const float rx = 480.0f, ry = 259.0f, rw = 150.0f, rh = 91.0f;

    tm_point(0.0f, 0.0f, rx, ry, rw, rh, &mx, &my);
    assert(feq(mx, rx, 1e-4f) && feq(my, ry, 1e-4f));            /* (0,0) top-left */
    tm_point(140.0f, 85.0f, rx, ry, rw, rh, &mx, &my);
    assert(feq(mx, rx + rw, 1e-4f) && feq(my, ry + rh, 1e-4f));  /* (140,85) bottom-right */
    tm_point(70.0f, 42.5f, rx, ry, rw, rh, &mx, &my);
    assert(feq(mx, rx + rw * 0.5f, 1e-4f) && feq(my, ry + rh * 0.5f, 1e-4f));

    assert(tm_point_in_bounds(0.0f, 0.0f) == 1);
    assert(tm_point_in_bounds(140.0f, 85.0f) == 1);
    assert(tm_point_in_bounds(70.0f, 42.5f) == 1);
    assert(tm_point_in_bounds(-5.0f, 42.5f) == 0);
    assert(tm_point_in_bounds(145.0f, 42.5f) == 0);
    assert(tm_point_in_bounds(70.0f, -1.0f) == 0);
    assert(tm_point_in_bounds(70.0f, 86.0f) == 0);

    /* All four boundary midpoints land inside the box. */
    tm_point(0.0f, 42.5f, rx, ry, rw, rh, &mx, &my);
    assert(tm_point_in_box(mx, my, rx, ry, rw, rh));
    tm_point(140.0f, 42.5f, rx, ry, rw, rh, &mx, &my);
    assert(tm_point_in_box(mx, my, rx, ry, rw, rh));
    tm_point(70.0f, 0.0f, rx, ry, rw, rh, &mx, &my);
    assert(tm_point_in_box(mx, my, rx, ry, rw, rh));
    tm_point(70.0f, 85.0f, rx, ry, rw, rh, &mx, &my);
    assert(tm_point_in_box(mx, my, rx, ry, rw, rh));

    /* Default rect at 640x360 is (480,259) 150x91. */
    float drx, dry, drw, drh;
    tm_default_rect(640.0f, 360.0f, &drx, &dry, &drw, &drh);
    assert(feq(drx, 480.0f, 1e-4f) && feq(dry, 259.0f, 1e-4f));
    assert(feq(drw, 150.0f, 1e-4f) && feq(drh, 91.0f, 1e-4f));

    /* Attack arrows: team 0 -> right (+x, x=140), team 1 -> left (x=0). */
    float ax, ay; int dir;
    tm_attack_arrow(0, rx, ry, rw, rh, &ax, &ay, &dir);
    assert(dir == 1 && feq(ax, rx + rw - 5.0f, 1e-4f));
    tm_attack_arrow(1, rx, ry, rw, rh, &ax, &ay, &dir);
    assert(dir == -1 && feq(ax, rx + 5.0f, 1e-4f));
    assert(feq(tm_attack_dir_x(0), 1.0f, 1e-6f));
    assert(feq(tm_attack_dir_x(1), -1.0f, 1e-6f));
}

/* ---------- 2. players / ball / carrier model ---------- */

static void test_map_model(void)
{
    GameState g;
    TmMapModel m;
    int t, i, idx;

    clear_state(&g);
    for (t = 0; t < 2; t++) {
        for (i = 0; i < GAME_TEAM_SIZE; i++) {
            g.players[t][i].x = 5.0f + (float)i * 8.0f;
            g.players[t][i].z = 10.0f + (float)t * 40.0f;
            g.players[t][i].off = 0;
        }
    }
    tm_build_model(&g, 480.0f, 259.0f, 150.0f, 91.0f, 1, 3, 4, &m);
    assert(m.playerCount == 30);
    assert(m.teamCounts[0] == 15 && m.teamCounts[1] == 15);
    for (i = 0; i < m.playerCount; i++) {
        assert(tm_point_in_box(m.players[i].sx, m.players[i].sy, m.rx, m.ry, m.rw, m.rh));
    }

    /* Sin-bin (off==1) and sent-off (off==2) are not on-pitch dots. */
    g.players[0][2].off = 1;
    g.players[1][5].off = 2;
    tm_build_model(&g, 480.0f, 259.0f, 150.0f, 91.0f, 1, 3, 4, &m);
    assert(m.playerCount == 28);
    assert(m.teamCounts[0] == 14 && m.teamCounts[1] == 14);
    assert(tm_find_dot(&m, 0, 2) == -1);
    assert(tm_find_dot(&m, 1, 5) == -1);

    /* Carrier ring identity. */
    g.players[0][2].off = 0;
    g.players[1][5].off = 0;
    g.has_ball = 1; g.ball_team = 1; g.ball_player = 7;
    tm_build_model(&g, 480.0f, 259.0f, 150.0f, 91.0f, 1, 3, 4, &m);
    assert(m.carrierTeam == 1 && m.carrierIndex == 7);
    idx = tm_find_dot(&m, 1, 7);
    assert(idx >= 0 && m.carrierDotIdx == idx);
    g.players[1][7].off = 1;
    tm_build_model(&g, 480.0f, 259.0f, 150.0f, 91.0f, 1, 3, 4, &m);
    assert(m.carrierTeam == -1 && m.carrierDotIdx == -1);
    g.players[1][7].off = 0;
    g.has_ball = 0;

    /* Spectator strips human-only rings; human build keeps them. */
    tm_build_model(&g, 480.0f, 259.0f, 150.0f, 91.0f, 1, 3, 4, &m);
    assert(m.humanSelectedDotIdx == -1 && m.humanAssistDotIdx == -1);
    g.has_ball = 1; g.ball_team = 0; g.ball_player = 9;
    tm_build_model(&g, 480.0f, 259.0f, 150.0f, 91.0f, 0, 3, 4, &m);
    assert(m.humanSelectedDotIdx == tm_find_dot(&m, 0, 3));
    assert(m.humanAssistDotIdx == tm_find_dot(&m, 0, 4));

    /* Ball UV + landing spot. */
    g.ball.x = 35.0f; g.ball.z = 21.25f;
    tm_build_model(&g, 480.0f, 259.0f, 150.0f, 91.0f, 1, -1, -1, &m);
    assert(feq(m.ballU, 0.25f, 1e-5f) && feq(m.ballV, 0.25f, 1e-5f));

    float lx, lz;
    tm_land_point(70.0f, 42.5f, 0.11f, 0.0f, 0.0f, 0.0f, &lx, &lz);
    assert(feq(lx, 70.0f, 1e-4f) && feq(lz, 42.5f, 1e-4f));
    tm_land_point(70.0f, 42.5f, 10.0f, 20.0f, 8.0f, -10.0f, &lx, &lz);
    assert(lx > 70.0f && lz < 42.5f && lx <= 139.0f && lz >= 1.0f);
    tm_land_point(135.0f, 80.0f, 20.0f, 60.0f, 30.0f, 60.0f, &lx, &lz);
    assert(feq(lx, 139.0f, 1e-4f) && feq(lz, 84.0f, 1e-4f)); /* clamped inside pitch */

    /* Hurling law geometry: 13/20/65 lines, NO 40m arc, 20m penalty spot. */
    float xs[6];
    assert(tm_law_lines(xs) == 6);
    assert(feq(xs[0], 13.0f, 1e-6f) && feq(xs[1], 20.0f, 1e-6f) && feq(xs[2], 65.0f, 1e-6f));
    assert(feq(xs[3], 75.0f, 1e-6f) && feq(xs[4], 120.0f, 1e-6f) && feq(xs[5], 127.0f, 1e-6f));
    assert(feq(tm_halfway_x(), 70.0f, 1e-6f));
    assert(feq(tm_scoring_arc_radius(), 0.0f, 1e-6f)); /* no Gaelic 40m scoring arc in hurling */
    assert(feq(tm_penalty_spot_dist(), 20.0f, 1e-6f));
    float sx, sz;
    tm_scoring_arc_point(0, 0.0f, &sx, &sz);
    assert(feq(sx, 70.0f, 1e-4f) && feq(sz, 42.5f, 1e-4f)); /* stub: no arc exists to sample */
    tm_scoring_arc_point(1, 0.0f, &sx, &sz);
    assert(feq(sx, 70.0f, 1e-4f) && feq(sz, 42.5f, 1e-4f));
}

/* ---------- 3. named context states, prefs, labels ---------- */

static void test_context_selection(void)
{
    GameState g;

    /* Named states + prefs are fixed vocabularies. */
    assert(strcmp(tcs_context_name(TCS_TACTICAL_WIDE), "tactical-wide") == 0);
    assert(strcmp(tcs_context_name(TCS_BROADCAST_FOLLOW), "broadcast-follow") == 0);
    assert(strcmp(tcs_context_name(TCS_CLOSE_CONTEST), "close-contest") == 0);
    assert(strcmp(tcs_context_name(TCS_GOAL_RESTART), "goal-restart") == 0);
    assert(strcmp(tcs_context_name(TCS_REPLAY_CUTAWAY), "replay-cutaway") == 0);
    assert(strcmp(tcs_pref_name(TCS_PREF_AUTO), "auto") == 0);
    assert(strcmp(tcs_pref_name(TCS_PREF_BROADCAST), "broadcast") == 0);
    assert(strcmp(tcs_pref_name(TCS_PREF_TACTICAL), "tactical") == 0);
    assert(strcmp(tcs_pref_name(TCS_PREF_CLOSE), "close action") == 0);
    assert(tcs_pref_next(TCS_PREF_AUTO) == TCS_PREF_BROADCAST);
    assert(tcs_pref_next(TCS_PREF_BROADCAST) == TCS_PREF_TACTICAL);
    assert(tcs_pref_next(TCS_PREF_TACTICAL) == TCS_PREF_CLOSE);
    assert(tcs_pref_next(TCS_PREF_CLOSE) == TCS_PREF_AUTO);

    /* Normal open play -> broadcast-follow (auto). */
    clear_state(&g);
    g.has_ball = 1; g.ball_team = 0; g.ball_player = 5;
    g.players[0][5].x = 70.0f; g.players[0][5].z = 42.5f;
    g.ball.x = 70.0f; g.ball.z = 42.5f; g.ball.height = 0.4f;
    assert(tcs_auto_context(&g) == TCS_BROADCAST_FOLLOW);
    assert(tcs_select(&g, TCS_PREF_AUTO, TCS_BROADCAST_FOLLOW, 5.0f) == TCS_BROADCAST_FOLLOW);

    /* Manual prefs force geometry regardless of context. */
    assert(tcs_select(&g, TCS_PREF_BROADCAST, TCS_TACTICAL_WIDE, 0.0f) == TCS_BROADCAST_FOLLOW);
    assert(tcs_select(&g, TCS_PREF_TACTICAL, TCS_BROADCAST_FOLLOW, 0.0f) == TCS_TACTICAL_WIDE);
    assert(tcs_select(&g, TCS_PREF_CLOSE, TCS_BROADCAST_FOLLOW, 0.0f) == TCS_CLOSE_CONTEST);

    /* Long flight -> tactical-wide (receiver + drop both kept). */
    clear_state(&g);
    g.has_ball = 0; g.ball.in_flight = 1; g.ball.height = 9.0f;
    g.ball.x = 55.0f; g.ball.z = 40.0f;
    g.ball.velocity_x = 18.0f; g.ball.velocity_z = 3.0f; g.ball.velocity_y = 6.0f;
    assert(tcs_auto_context(&g) == TCS_TACTICAL_WIDE);

    /* Kick-out in flight from own square -> tactical-wide, not goal-line close. */
    clear_state(&g);
    g.has_ball = 0; g.kickout_in_progress = 1; g.from_kickout = 1;
    g.ball.in_flight = 1; g.ball.height = 12.0f;
    g.ball.x = 8.0f; g.ball.z = 42.5f;
    g.ball.velocity_x = 22.0f; g.ball.velocity_y = 10.0f;
    assert(tcs_auto_context(&g) == TCS_TACTICAL_WIDE);

    /* Goalmouth contest (not a restart) -> close-contest. */
    clear_state(&g);
    g.ball.x = 6.0f; g.ball.z = 42.5f; g.ball.height = 1.0f;
    assert(tcs_auto_context(&g) == TCS_CLOSE_CONTEST);
    g.ball.x = 134.0f;
    assert(tcs_auto_context(&g) == TCS_CLOSE_CONTEST);

    /* Crowded loose ball -> close-contest. */
    clear_state(&g);
    g.ball.x = 70.0f; g.ball.z = 42.5f; g.ball.height = 0.8f;
    for (i_tight_fixture(&g, 0), i_tight_fixture(&g, 1); 0; ) { }
    assert(tcs_auto_context(&g) == TCS_CLOSE_CONTEST);

    /* Mark -> close-contest (play-on flag or fresh mark clock). */
    clear_state(&g);
    g.mark_play_on = 1;
    assert(tcs_auto_context(&g) == TCS_CLOSE_CONTEST);
    clear_state(&g);
    g.mark_clock = 15.0f;
    assert(tcs_auto_context(&g) == TCS_CLOSE_CONTEST);

    /* Any real restart / penalty -> goal-restart, immediate entry. */
    clear_state(&g);
    g.restart_pending = 1; g.restart_type = GAME_RESTART_KICKOUT;
    assert(tcs_auto_context(&g) == TCS_GOAL_RESTART);
    assert(tcs_select(&g, TCS_PREF_AUTO, TCS_BROADCAST_FOLLOW, 0.0f) == TCS_GOAL_RESTART);
    clear_state(&g);
    g.penalty_active = 1;
    assert(tcs_auto_context(&g) == TCS_GOAL_RESTART);

    /* Prompt exit: goal-restart never lingers once play is live again. */
    clear_state(&g);
    g.has_ball = 1; g.ball_team = 0; g.ball_player = 5;
    g.players[0][5].x = 70.0f; g.players[0][5].z = 42.5f;
    assert(tcs_select(&g, TCS_PREF_AUTO, TCS_GOAL_RESTART, 0.0f) == TCS_BROADCAST_FOLLOW);
    assert(tcs_select(&g, TCS_PREF_AUTO, TCS_REPLAY_CUTAWAY, 0.0f) == TCS_BROADCAST_FOLLOW);

    /* Minimum dwell: fresh mode is held briefly, then auto context wins. */
    assert(tcs_select(&g, TCS_PREF_AUTO, TCS_TACTICAL_WIDE, 0.1f) == TCS_TACTICAL_WIDE);
    assert(tcs_select(&g, TCS_PREF_AUTO, TCS_TACTICAL_WIDE, 2.0f) == TCS_BROADCAST_FOLLOW);
}

static int i_tight_fixture(GameState *g, int team)
{
    int i;
    for (i = 0; i < 4; i++) {
        g->players[team][i].x = 70.0f + (float)(i - 2) * 2.0f;
        g->players[team][i].z = 42.5f + (float)(i - 2) * 1.5f;
        g->players[team][i].off = 0;
    }
    return 0;
}

static void test_context_labels(void)
{
    GameState g;
    const char *s;

    clear_state(&g);
    assert(strcmp(tcs_context_label(&g, 0, 0, 0), "") == 0);
    assert(strcmp(tcs_context_label(&g, 1, 0, 0), "Replay") == 0);
    assert(strcmp(tcs_context_label(&g, 0, 1, 0), "Half-time") == 0);
    assert(strcmp(tcs_context_label(&g, 0, 0, 1), "Full-time") == 0);

    /* Restarts use Hurling terms only. */
    g.restart_pending = 1;
    g.restart_type = GAME_RESTART_KICKOUT;
    assert(strcmp(tcs_context_label(&g, 0, 0, 0), "Puck-out") == 0);
    g.restart_type = GAME_RESTART_65M;
    assert(strcmp(tcs_context_label(&g, 0, 0, 0), "65m free") == 0);
    g.restart_type = GAME_RESTART_FREE;
    assert(strcmp(tcs_context_label(&g, 0, 0, 0), "Free") == 0);
    g.restart_type = GAME_RESTART_SIDELINE;
    assert(strcmp(tcs_context_label(&g, 0, 0, 0), "Sideline cut") == 0);
    g.restart_type = GAME_RESTART_PENALTY;
    assert(strcmp(tcs_context_label(&g, 0, 0, 0), "Penalty") == 0);
    g.restart_type = GAME_RESTART_THROW_IN;
    assert(strcmp(tcs_context_label(&g, 0, 0, 0), "Throw-in") == 0);
    g.restart_pending = 0;

    /* Major events only; routine disposals never print. */
    g.event_time = 1.5f;
    g.event = GAME_EVENT_GOAL;    assert(strcmp(tcs_context_label(&g, 0, 0, 0), "Goal") == 0);
    g.event = GAME_EVENT_POINT;   assert(strcmp(tcs_context_label(&g, 0, 0, 0), "Point") == 0);
    g.event = GAME_EVENT_65M_FREE; assert(strcmp(tcs_context_label(&g, 0, 0, 0), "65m free") == 0);
    g.event = GAME_EVENT_WIDE;    assert(strcmp(tcs_context_label(&g, 0, 0, 0), "Wide") == 0);
    g.event = GAME_EVENT_KICKED;  assert(strcmp(tcs_context_label(&g, 0, 0, 0), "") == 0);
    g.event = GAME_EVENT_HANDPASSED; assert(strcmp(tcs_context_label(&g, 0, 0, 0), "") == 0);
    g.event = GAME_EVENT_SOLOED;  assert(strcmp(tcs_context_label(&g, 0, 0, 0), "") == 0);
    g.event = GAME_EVENT_TACKLE;  assert(strcmp(tcs_context_label(&g, 0, 0, 0), "") == 0);
    g.event = GAME_EVENT_KICKOUT_MARK;
    assert(strcmp(tcs_context_label(&g, 0, 0, 0), "Mark") == 0);
    g.event = GAME_EVENT_BLACK_CARD;
    assert(strcmp(tcs_context_label(&g, 0, 0, 0), "Black card") == 0);
    g.event = GAME_EVENT_NONE; g.event_time = 0.0f;
    g.advantage_time = 2.0f;
    assert(strcmp(tcs_context_label(&g, 0, 0, 0), "Advantage") == 0);
    g.advantage_time = 0.0f;

    /* No label ever carries human-control/tutorial strings or other sports' terms. */
    {
        static const char *forbidden[] = {
            "d-pad", "WASD", "R/B", "SPACE", "[M]", "press", "Kick-out", "45m", "Centre bounce"
        };
        int rt, ev;
        unsigned fi;
        for (rt = 0; rt <= 10; rt++) {
            clear_state(&g);
            g.restart_pending = 1; g.restart_type = rt;
            s = tcs_context_label(&g, 0, 0, 0);
            for (fi = 0; fi < sizeof forbidden / sizeof forbidden[0]; fi++) {
                assert(strstr(s, forbidden[fi]) == NULL);
            }
        }
        for (ev = 0; ev < GAME_EVENT_COUNT; ev++) {
            clear_state(&g);
            g.event = ev; g.event_time = 1.5f;
            s = tcs_context_label(&g, 0, 0, 0);
            for (fi = 0; fi < sizeof forbidden / sizeof forbidden[0]; fi++) {
                assert(strstr(s, forbidden[fi]) == NULL);
            }
            /* Centre event text ("Kick" etc.) is never reused as spectator line. */
            assert(strcmp(s, "Kick") != 0);
        }
    }
}

/* ---------- 4. safe lane, continuity, NDC fit ---------- */

static void project_ndc(TcsVec3 pos, TcsVec3 tgt, float fovyDeg, TcsVec3 p, float *ndcX, float *ndcY, float *zcOut)
{
    TcsVec3 F = tcs_vnorm(tcs_vsub(tgt, pos));
    TcsVec3 R = tcs_vnorm(tcs_vcross(F, tcs_v3(0.0f, 1.0f, 0.0f)));
    TcsVec3 U = tcs_vnorm(tcs_vcross(R, F));
    TcsVec3 v = tcs_vsub(p, pos);
    float zc = tcs_vdot(v, F);
    float tanH = tanf(fovyDeg * (TM_PI_F / 180.0f) * 0.5f);
    *zcOut = zc;
    if (zc < 1e-4f) { *ndcX = 99.0f; *ndcY = 99.0f; return; }
    *ndcX = tcs_vdot(v, R) / (zc * tanH * (16.0f / 9.0f));
    *ndcY = tcs_vdot(v, U) / (zc * tanH);
}

static void fill_path_state(GameState *g, float t)
{
    float bx = 70.0f + 52.0f * sinf(0.37f * t);
    float bz = 42.5f + 29.0f * sinf(0.53f * t + 1.0f);
    float bh = 0.4f + 7.0f * (0.5f + 0.5f * sinf(0.9f * t + 0.7f));
    float px = 70.0f + 52.0f * sinf(0.37f * (t - 0.05f));
    float pz = 42.5f + 29.0f * sinf(0.53f * (t - 0.05f) + 1.0f);
    clear_state(&g[0]);
    g->ball.x = bx; g->ball.z = bz; g->ball.height = bh;
    g->ball.velocity_x = (bx - px) / 0.05f;
    g->ball.velocity_z = (bz - pz) / 0.05f;
    g->ball.velocity_y = (t > 1.0f) ? 4.0f * cosf(0.9f * t + 0.7f) : 0.0f;
    g->ball.in_flight = (bh > 2.5f) ? 1 : 0;
    g->has_ball = (bh <= 2.5f) ? 1 : 0;
    g->ball_team = 0; g->ball_player = 5;
    g->players[0][5].x = bx; g->players[0][5].z = bz; g->players[0][5].off = 0;
    g->players[1][5].x = bx + 3.0f; g->players[1][5].z = bz + 2.0f; g->players[1][5].off = 0;
}

static void test_camera_sequences(void)
{
    static const float dts[2] = { 1.0f / 60.0f, 1.0f / 15.0f };
    int di, step;
    for (di = 0; di < 2; di++) {
        float dt = dts[di];
        int steps = (int)(20.0f / dt);
        TcsCamState cam;
        TcsVec3 prevPos = { 0.0f, 0.0f, 0.0f }, prevF = { 0.0f, -1.0f, 0.0f };
        int havePrev = 0;
        memset(&cam, 0, sizeof cam);
        cam.mode = TCS_BROADCAST_FOLLOW;
        for (step = 0; step <= steps; step++) {
            float t = (float)step * dt;
            GameState g;
            float nx, ny, zcB, zcC;
            fill_path_state(&g, t);
            /* Sprinkle a real restart window mid-sequence (t in [9,11]). */
            if (t > 9.0f && t < 11.0f) { g.restart_pending = 1; g.restart_type = GAME_RESTART_KICKOUT; }
            tcs_step_camera(&cam, &g, TCS_PREF_AUTO, dt);

            /* Safe lane box (spec section 3, conservative interior). */
            assert(fabsf(cam.pos.x) <= 56.0f);
            assert(cam.pos.y >= 14.0f && cam.pos.y <= 20.5f);
            assert(cam.pos.z >= 43.9f && cam.pos.z <= 50.4f);   /* gantry on the near stand roof edge */
            assert(cam.pos.z < 50.5f); /* clear of near-roof front edge */
            assert(fabsf(cam.tgt.x) <= 72.0f);
            assert(cam.tgt.z >= -38.0f && cam.tgt.z <= 40.0f);
            assert(cam.tgt.y >= 0.8f && cam.tgt.y <= 4.0f);
            assert(cam.fovy > 0.0f && cam.fovy <= 85.0f);

            /* Sightline samples never enter roof / stand zones. */
            {
                int k;
                for (k = 0; k <= 20; k++) {
                    float u = (float)k / 20.0f;
                    float px = cam.pos.x + (cam.tgt.x - cam.pos.x) * u;
                    float py = cam.pos.y + (cam.tgt.y - cam.pos.y) * u;
                    float pz = cam.pos.z + (cam.tgt.z - cam.pos.z) * u;
                    assert(!(pz >= 50.5f && py <= 14.0f));
                    assert(fabsf(px) < 80.0f);
                    assert(pz < 51.5f);
                }
            }

            /* Ball + context anchor inside safe NDC box every frame. */
            project_ndc(cam.pos, cam.tgt, cam.fovy, tcs_ball_world(&g), &nx, &ny, &zcB);
            assert(zcB > 0.0f && fabsf(nx) <= 0.88f && fabsf(ny) <= 0.86f);
            project_ndc(cam.pos, cam.tgt, cam.fovy, tcs_context_point(&g), &nx, &ny, &zcC);
            if (cam.flightAge <= 0.0f || cam.flightAge > 1.15f)   /* the landing spot is eased into view after a strike */
                assert(zcC > 0.0f && fabsf(nx) <= 0.88f && fabsf(ny) <= 0.86f);

            /* Continuity: bounded speed and angular speed, no hard cuts. */
            if (havePrev && dt > 0.0f) {
                float speed = tcs_vlen(tcs_vsub(cam.pos, prevPos)) / dt;
                TcsVec3 F = tcs_vnorm(tcs_vsub(cam.tgt, cam.pos));
                float dot = tm_clampf(tcs_vdot(prevF, F), -1.0f, 1.0f);
                float ang = acosf(dot) * (180.0f / TM_PI_F) / dt;
                assert(speed < 38.0f);
                assert(ang < 180.0f);
            }
            prevPos = cam.pos;
            prevF = tcs_vnorm(tcs_vsub(cam.tgt, cam.pos));
            havePrev = 1;
        }
    }
}

/* A strike must not cut away from the striker: held for a beat, then a pan without a zoom jump. */
static void test_strike_is_followed_not_cut(void)
{
    const float dt = 1.0f / 60.0f;
    int dir, i;
    for (dir = -1; dir <= 1; dir += 2) {
        TcsCamState cam;
        GameState g;
        float bx = 60.0f, prev, held;
        memset(&cam, 0, sizeof cam);
        clear_state(&g);
        g.ball.x = bx; g.ball.z = 40.0f; g.ball.height = 1.0f;
        g.has_ball = 1; g.ball_team = 0; g.ball_player = 5;
        g.players[0][5].x = bx; g.players[0][5].z = 40.0f;
        for (i = 0; i < 240; i++) tcs_step_camera(&cam, &g, TCS_PREF_AUTO, dt);
        held = prev = cam.fovy;
        g.has_ball = 0; g.ball.in_flight = 1;
        g.ball.velocity_x = 26.0f * (float)dir; g.ball.velocity_y = 12.0f;
        for (i = 0; i < 90; i++) {
            float nx, ny, zc;
            g.ball.x += g.ball.velocity_x * dt; g.ball.height += g.ball.velocity_y * dt; g.ball.velocity_y -= 9.8f * dt;
            tcs_step_camera(&cam, &g, TCS_PREF_AUTO, dt);
            assert(fabsf(cam.fovy - prev) < 2.0f);
            project_ndc(cam.pos, cam.tgt, cam.fovy, tcs_ball_world(&g), &nx, &ny, &zc);
            assert(zc > 0.0f && fabsf(nx) <= 0.88f && fabsf(ny) <= 0.86f);
            if (i == 14) {   /* a quarter of a second later the striker is still in shot */
                project_ndc(cam.pos, cam.tgt, cam.fovy, tcs_world_of(bx, 1.0f, 40.0f), &nx, &ny, &zc);
                assert(zc > 0.0f && fabsf(nx) < 0.9f && fabsf(ny) < 0.9f && cam.fovy < held * 1.8f);
            }
            prev = cam.fovy;
        }
    }
}

/* ---------- 5. sim invariance over 3600 ticks ---------- */

static void test_sim_invariance(void)
{
    GameState a, b;
    GameInput input;
    TcsCamState cam;
    int tick;
    memset(&input, 0, sizeof input);
    memset(&cam, 0, sizeof cam);
    cam.mode = TCS_BROADCAST_FOLLOW;
    game_init(&a);
    game_init(&b);
    assert(game_state_hash(&a) == game_state_hash(&b));
    for (tick = 0; tick < 3600; tick++) {
        GameInput before = input;
        game_update(&a, input, 1.0f / 60.0f);
        /* Pure helpers run only on A, after the sim tick. */
        {
            TmMapModel m;
            tm_build_model(&a, 480.0f, 259.0f, 150.0f, 91.0f, 1, -1, -1, &m);
            tcs_step_camera(&cam, &a, TCS_PREF_AUTO, 1.0f / 60.0f);
            (void)tcs_select(&a, TCS_PREF_AUTO, cam.mode, cam.modeAge);
            (void)tcs_context_label(&a, 0, 0, 0);
            (void)m;
        }
        game_update(&b, input, 1.0f / 60.0f);
        assert(memcmp(&before, &input, sizeof input) == 0);
        assert(game_state_hash(&a) == game_state_hash(&b));
    }
}


/* #695 lower-third score card: goal/point detection, subtitle, expiry. */
static void test_score_card(void)
{
    TcsCard c;
    int pg[2] = { 0, 0 }, pp[2] = { 0, 0 };
    int cg[2] = { 1, 0 }, cp[2] = { 0, 2 };
    tcs_card_init(&c);
    assert(!tcs_card_active(&c));
    /* goal for team 0 wins over team 1's points in the same snapshot pair */
    assert(tcs_card_on_scores(&c, pg, pp, cg, cp, "North Coast", "River County") == 1);
    assert(tcs_card_active(&c));
    assert(c.team == 0);
    assert(strcmp(c.title, "GOAL") == 0);
    assert(strstr(c.sub, "North Coast 1-00 (3)") != NULL);
    /* expiry */
    tcs_card_step(&c, 5.0f);
    assert(!tcs_card_active(&c));
    /* unchanged scores trigger nothing */
    assert(tcs_card_on_scores(&c, cg, cp, cg, cp, "North Coast", "River County") == 0);
    assert(!tcs_card_active(&c));
    /* point for team 1 */
    {
        int cg2[2] = { 1, 0 }, cp2[2] = { 0, 3 };
        assert(tcs_card_on_scores(&c, cg, cp, cg2, cp2, "North Coast", "River County") == 1);
        assert(c.team == 1);
        assert(strcmp(c.title, "POINT") == 0);
        assert(strstr(c.sub, "River County 0-03 (3)") != NULL);
    }
    /* a fresh goal replaces a live point card and refreshes the ttl */
    {
        int pg2[2] = { 1, 0 }, pp2[2] = { 0, 3 };
        int cg3[2] = { 1, 1 }, cp3[2] = { 0, 3 };
        float before = c.ttl;
        assert(tcs_card_on_scores(&c, pg2, pp2, cg3, cp3, "North Coast", "River County") == 1);
        assert(strcmp(c.title, "GOAL") == 0);
        assert(c.ttl >= before);
    }
}

int main(void)
{
    test_map_transform();
    test_map_model();
    test_context_selection();
    test_context_labels();
    test_camera_sequences();
    test_strike_is_followed_not_cut();
    test_sim_invariance();
    test_score_card();
    printf("tactical_map_camera_tests: all passed\n");
    return 0;
}
