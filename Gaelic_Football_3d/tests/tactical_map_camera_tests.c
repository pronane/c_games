/*
 * tactical_map_camera_tests.c — deterministic tests for the pure tactical map (#1033)
 * and context camera (#1031) headers. Links the sim lib so the final test can prove
 * calling every pure helper on run A for 3600 ticks never changes run B's sim hash.
 */
#include "tactical_camera.h"
#include "game.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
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

    /* Gaelic law geometry: 13/20/45 lines, 40m arc, 11m penalty spot. */
    float xs[6];
    assert(tm_law_lines(xs) == 6);
    assert(feq(xs[0], 13.0f, 1e-6f) && feq(xs[1], 20.0f, 1e-6f) && feq(xs[2], 45.0f, 1e-6f));
    assert(feq(xs[3], 95.0f, 1e-6f) && feq(xs[4], 120.0f, 1e-6f) && feq(xs[5], 127.0f, 1e-6f));
    assert(feq(tm_halfway_x(), 70.0f, 1e-6f));
    assert(feq(tm_scoring_arc_radius(), 40.0f, 1e-6f));
    assert(feq(tm_penalty_spot_dist(), 11.0f, 1e-6f));
    float sx, sz;
    tm_scoring_arc_point(0, 0.0f, &sx, &sz);
    assert(feq(sx, 40.0f, 1e-4f) && feq(sz, 42.5f, 1e-4f));
    tm_scoring_arc_point(1, 0.0f, &sx, &sz);
    assert(feq(sx, 100.0f, 1e-4f) && feq(sz, 42.5f, 1e-4f));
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

    /* Restarts use Gaelic terms only. */
    g.restart_pending = 1;
    g.restart_type = GAME_RESTART_KICKOUT;
    assert(strcmp(tcs_context_label(&g, 0, 0, 0), "Kick-out") == 0);
    g.restart_type = GAME_RESTART_FORTY_FIVE;
    assert(strcmp(tcs_context_label(&g, 0, 0, 0), "45m free") == 0);
    g.restart_type = GAME_RESTART_FREE;
    assert(strcmp(tcs_context_label(&g, 0, 0, 0), "Free") == 0);
    g.restart_type = GAME_RESTART_SIDELINE;
    assert(strcmp(tcs_context_label(&g, 0, 0, 0), "Sideline") == 0);
    g.restart_type = GAME_RESTART_PENALTY;
    assert(strcmp(tcs_context_label(&g, 0, 0, 0), "Penalty") == 0);
    g.restart_type = GAME_RESTART_THROW_IN;
    assert(strcmp(tcs_context_label(&g, 0, 0, 0), "Throw-in") == 0);
    g.restart_pending = 0;

    /* Major events only; routine disposals never print. */
    g.event_time = 1.5f;
    g.event = GAME_EVENT_GOAL;    assert(strcmp(tcs_context_label(&g, 0, 0, 0), "Goal") == 0);
    g.event = GAME_EVENT_POINT;   assert(strcmp(tcs_context_label(&g, 0, 0, 0), "Point") == 0);
    g.event = GAME_EVENT_TWO_POINT; assert(strcmp(tcs_context_label(&g, 0, 0, 0), "2-point") == 0);
    g.event = GAME_EVENT_WIDE;    assert(strcmp(tcs_context_label(&g, 0, 0, 0), "Wide") == 0);
    g.event = GAME_EVENT_KICKED;  assert(strcmp(tcs_context_label(&g, 0, 0, 0), "") == 0);
    g.event = GAME_EVENT_HANDPASSED; assert(strcmp(tcs_context_label(&g, 0, 0, 0), "") == 0);
    g.event = GAME_EVENT_SOLOED;  assert(strcmp(tcs_context_label(&g, 0, 0, 0), "") == 0);
    g.event = GAME_EVENT_TACKLE;  assert(strcmp(tcs_context_label(&g, 0, 0, 0), "") == 0);
    g.event = GAME_EVENT_ADVANCED_MARK;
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
            "d-pad", "WASD", "R/B", "SPACE", "[M]", "press", "Puck-out", "65m", "Centre bounce"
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
            float nx, ny, zcB;
            fill_path_state(&g, t);
            /* Sprinkle a real restart window mid-sequence (t in [9,11]). */
            if (t > 9.0f && t < 11.0f) { g.restart_pending = 1; g.restart_type = GAME_RESTART_KICKOUT; }
            tcs_step_camera(&cam, &g, TCS_PREF_AUTO, dt);

            /* Safe lane box (spec section 3, conservative interior). */
            assert(fabsf(cam.pos.x) <= TCS_LANE_X);
            assert(cam.pos.y >= TCS_LANE_Y0 && cam.pos.y <= TCS_LANE_Y1);
            assert(cam.pos.z >= TCS_LANE_Z0 && cam.pos.z <= TCS_LANE_Z1);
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

            /* The ball is inside the safe NDC box every frame. The landing spot is only eased in:
             * forcing it into the same frame as the kick made the lens jump (#1031). */
            project_ndc(cam.pos, cam.tgt, cam.fovy, tcs_ball_world(&g), &nx, &ny, &zcB);
            assert(zcB > 0.0f && fabsf(nx) <= 0.88f && fabsf(ny) <= 0.86f);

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

/* ---------- 4b. framing of real AI matches, against the TV reference on #1031 ---------- */

static void start_ai_match(GameState *g, unsigned seed)
{
    GaaMatchSettings settings;
    gaa_match_settings_default(&settings);
    game_apply_canonical_action_timing();
    game_init(g);
    game_set_teams(g, 0, 1, 9);
    g->enforce_three_v_three = g->ai_support = g->tactical_ai = g->use_role_profiles = 1;
    game_set_tactical_shape(g, 1, GAME_TACTIC_HIGH_PRESS);
    g->two_v_two_throw_in = g->keeper_sweeper = g->shoulder_barge = g->advantage_enabled = 1;
    game_apply_match_settings(g, &settings);
    game_start_half(g, 1);
    g->rng = seed;
}

static int cmp_float(const void *a, const void *b)
{
    float x = *(const float *)a, y = *(const float *)b;
    return x < y ? -1 : x > y;
}

static void test_match_framing(void)
{
    enum { SEEDS = 20, TICKS = 7200 };
    static float tilt[SEEDS * TICKS], height[SEEDS * TICKS], seen[SEEDS * TICKS];
    int n = 0, all = 0, ball_out = 0, seed, tick, enough = 0, cuts = 0;
    float zoom_worst = 0.0f;
    for (seed = 0; seed < SEEDS; seed++) {
        static GameState g;
        TcsCamState cam;
        float prev = 0.0f;
        memset(&cam, 0, sizeof cam);
        cam.mode = TCS_BROADCAST_FOLLOW;
        start_ai_match(&g, 424242u + (unsigned)seed * 7919u);
        for (tick = 0; tick < TICKS; tick++) {
            float nx, ny, zc;
            int t, i, count = 0;
            game_update_two(&g, NULL, NULL, 1.0f / 60.0f);
            tcs_step_camera(&cam, &g, TCS_PREF_AUTO, 1.0f / 60.0f);
            project_ndc(cam.pos, cam.tgt, cam.fovy, tcs_ball_world(&g), &nx, &ny, &zc);
            ball_out += !(fabsf(nx) < 0.98f && fabsf(ny) < 0.98f);
            cuts += cam.cut;
            if (tick > 0 && !cam.cut) {     /* a cut is a new picture, not a zoom */
                float rate = fabsf(cam.fovy - prev) / prev * 60.0f;     /* share of the lens per second */
                if (rate > zoom_worst) zoom_worst = rate;
            }
            prev = cam.fovy;
            all++;
            if (g.restart_pending || !tcs_carrier(&g)) continue;
            for (t = 0; t < GAME_MATCH_SIDE_COUNT; t++)
                for (i = 0; i < GAME_TEAM_SIZE; i++) {
                    const GamePlayer *p = &g.players[t][i];
                    if (p->off) continue;
                    project_ndc(cam.pos, cam.tgt, cam.fovy, tcs_world_of(p->x, 0.9f, p->z), &nx, &ny, &zc);
                    count += zc > 0.0f && fabsf(nx) < 1.0f && fabsf(ny) < 1.0f;
                }
            {
                TcsVec3 look = tcs_vnorm(tcs_vsub(cam.tgt, cam.pos));
                const GamePlayer *c = tcs_carrier(&g);
                float distance = tcs_vlen(tcs_vsub(tcs_world_of(c->x, 0.9f, c->z), cam.pos));
                tilt[n] = asinf(-look.y) * 180.0f / TM_PI_F;
                height[n] = 1.85f / (2.0f * distance * tanf(cam.fovy * TM_PI_F / 360.0f));
                seen[n] = (float)count;
                enough += count >= 8;
                n++;
            }
        }
    }
    assert(n > 1000);
    qsort(tilt, (size_t)n, sizeof tilt[0], cmp_float);
    qsort(height, (size_t)n, sizeof height[0], cmp_float);
    qsort(seen, (size_t)n, sizeof seen[0], cmp_float);
    printf("match framing (%d held frames): tilt median %.1f, p10 %.1f, p90 %.1f, max %.1f deg; "
           "player height median %.1f%%; players in shot median %.0f, eight or more %.0f%% of the time; "
           "ball out of shot %d of %d; fastest zoom %.2f of the lens per second; %d cuts\n",
           n, tilt[n / 2], tilt[n / 10], tilt[n * 9 / 10], tilt[n - 1], 100.0f * height[n / 2], seen[n / 2],
           100.0f * (float)enough / (float)n, ball_out, all, zoom_worst, cuts);
    fflush(stdout);
    assert(ball_out == 0);
    assert(tilt[n / 10] >= 10.0f && tilt[n * 9 / 10] <= 28.0f);
    /* The owner's match recordings: about 12 players in the picture, 5-6% of its height when wide, 9-11% when tight. */
    assert(height[n / 2] >= 0.07f && height[n / 2] <= 0.095f);
    assert(seen[n / 2] >= 11.0f && seen[n / 2] <= 16.0f);
    assert(zoom_worst < 3.0f);
    assert(cuts <= SEEDS * 12);      /* only when the ball is placed for a restart: a few a minute at most */
}

/* ---------- 4c. the same gantry when you are playing ---------- */

static void test_play_framing(void)
{
    enum { SEEDS = 10, TICKS = 7200 };
    static float seen[SEEDS * TICKS], watched[SEEDS * TICKS];
    int n = 0, near_you = 0, you_out = 0, ball_out = 0, seed, tick;
    float open_plain = 0.0f, open_charging = 0.0f, zoom_worst = 0.0f;
    for (seed = 0; seed < SEEDS; seed++) {
        static GameState g;
        TcsCamState cam;
        TcsPlayLens lens;
        float prev = 0.0f;
        memset(&cam, 0, sizeof cam);
        memset(&lens, 0, sizeof lens);
        cam.mode = TCS_BROADCAST_FOLLOW;
        start_ai_match(&g, 424242u + (unsigned)seed * 7919u);
        for (tick = 0; tick < TICKS; tick++) {
            float nx, ny, zc, fovy, best = 1e9f, bx, bz;
            int t, i, you = 1, count = 0, tv = 0;
            TcsVec3 me;
            game_update_two(&g, NULL, NULL, 1.0f / 60.0f);
            tcs_step_camera(&cam, &g, TCS_PREF_AUTO, 1.0f / 60.0f);
            bx = g.ball.x; bz = g.ball.z;
            for (i = 1; i < GAME_TEAM_SIZE; i++) {      /* roughly who auto-switching gives you */
                const GamePlayer *p = &g.players[0][i];
                float d = hypotf(p->x - bx, p->z - bz);
                if (!p->off && d < best) { best = d; you = i; }
            }
            me = tcs_world_of(g.players[0][you].x, 1.0f, g.players[0][you].z);
            fovy = tcs_play_lens(&lens, &cam, &g, me, 0, 1.0f, 1.0f / 60.0f);
            project_ndc(cam.pos, cam.tgt, fovy, tcs_ball_world(&g), &nx, &ny, &zc);
            ball_out += !(fabsf(nx) < 0.98f && fabsf(ny) < 0.98f);
            if (tick > 0 && !cam.cut) zoom_worst = fmaxf(zoom_worst, fabsf(fovy - prev) / prev * 60.0f);
            prev = fovy;
            if (g.restart_pending || !tcs_carrier(&g)) continue;
            if (best < 20.0f) {
                near_you++;
                project_ndc(cam.pos, cam.tgt, fovy, me, &nx, &ny, &zc);
                you_out += !(fabsf(nx) < 1.0f && fabsf(ny) < 1.0f);
            }
            for (t = 0; t < GAME_MATCH_SIDE_COUNT; t++)
                for (i = 0; i < GAME_TEAM_SIZE; i++) {
                    const GamePlayer *p = &g.players[t][i];
                    if (p->off) continue;
                    project_ndc(cam.pos, cam.tgt, fovy, tcs_world_of(p->x, 0.9f, p->z), &nx, &ny, &zc);
                    count += zc > 0.0f && fabsf(nx) < 1.0f && fabsf(ny) < 1.0f;
                    project_ndc(cam.pos, cam.tgt, cam.fovy, tcs_world_of(p->x, 0.9f, p->z), &nx, &ny, &zc);
                    tv += zc > 0.0f && fabsf(nx) < 1.0f && fabsf(ny) < 1.0f;
                }
            seen[n] = (float)count;
            watched[n++] = (float)tv;
        }
        /* Hold a kick: the picture opens so that the far options can be seen. */
        open_plain += lens.fovy;
        for (tick = 0; tick < 60; tick++)
            tcs_play_lens(&lens, &cam, &g, tcs_ball_world(&g), 1, 1.0f, 1.0f / 60.0f);
        open_charging += lens.fovy;
    }
    qsort(seen, (size_t)n, sizeof seen[0], cmp_float);
    qsort(watched, (size_t)n, sizeof watched[0], cmp_float);
    printf("play framing (%d held frames): players in shot median %.0f (watching: %.0f), worst tenth %.0f; "
           "your man out of shot %.1f%% of the time near play; ball out %d; fastest zoom %.2f a second; "
           "lens %.1f, charging a kick %.1f deg\n",
           n, seen[n / 2], watched[n / 2], seen[n / 10], 100.0f * (float)you_out / (float)near_you, ball_out,
           zoom_worst, open_plain / SEEDS, open_charging / SEEDS);
    fflush(stdout);
    assert(ball_out == 0);
    assert(seen[n / 2] >= watched[n / 2] + 2.0f);
    assert((float)you_out < 0.03f * (float)near_you);
    assert(zoom_worst < 3.0f);
    assert(open_charging > open_plain * 1.1f);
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

/* ---------- 4d. close-ups while the ball is dead ---------- */

static void test_close_ups(void)
{
    enum { SEEDS = 20, TICKS = 7200 };
    int seed, tick, shots = 0, whistles = 0, live = 0, late = 0, off_centre = 0, blocked = 0, frames = 0;
    float longest = 0.0f, smallest = 9.0f, largest = 0.0f;
    for (seed = 0; seed < SEEDS; seed++) {
        static GameState g;
        TcsCloseUp c;
        int was = 0, pending = 0;
        memset(&c, 0, sizeof c);
        c.team = -1;
        start_ai_match(&g, 424242u + (unsigned)seed * 7919u);
        for (tick = 0; tick < TICKS; tick++) {
            int on;
            game_update_two(&g, NULL, NULL, 1.0f / 60.0f);
            on = tcs_close_step(&c, &g, 1.0f / 60.0f);
            whistles += g.restart_pending && !pending;
            pending = g.restart_pending;
            shots += on && !was;
            was = on;
            if (!on) continue;
            frames++;
            live += !g.restart_pending || g.ball.in_flight;
            late += g.restart_time > 0.02f;             /* the taker is ready: the picture must be the pitch */
            longest = fmaxf(longest, c.age);
            {
                const GamePlayer *p = &g.players[c.team][c.player];
                TcsVec3 man = tcs_world_of(p->x, 1.0f, p->z), to = tcs_vnorm(tcs_vsub(man, c.pos)), look = tcs_vnorm(tcs_vsub(c.tgt, c.pos));
                float d = tcs_vlen(tcs_vsub(man, c.pos)), tall = 1.8f / (2.0f * d * tanf(c.fovy * 0.5f / 57.29578f));
                off_centre += tcs_vdot(to, look) < cosf(c.fovy * 0.45f / 57.29578f);
                smallest = fminf(smallest, tall);
                largest = fmaxf(largest, tall);
                blocked += tcs_close_blocked(&g, c.team, c.player, c.pos, man);
            }
        }
    }
    printf("close-ups: %d in %d matches of 2 minutes (%d stoppages), longest %.1f s; the man fills %.0f to %.0f%% of the height; "
           "off centre %d, somebody across him %d of %d frames; with the ball live %d, after the taker is ready %d\n",
           shots, SEEDS, whistles, longest, 100.0f * smallest, 100.0f * largest, off_centre, blocked, frames, live, late);
    assert(shots >= SEEDS && shots <= whistles);
    assert(live == 0 && late == 0);
    assert(longest <= TCS_CLOSE_LONGEST + 0.05f);
    assert(smallest > 0.45f && largest < 0.95f);
    assert(off_centre * 50 < frames && blocked * 5 < frames);
}

int main(void)
{
    test_map_transform();
    test_map_model();
    test_context_selection();
    test_context_labels();
    test_camera_sequences();
    test_match_framing();
    test_play_framing();
    test_close_ups();
    test_sim_invariance();
    test_score_card();
    printf("tactical_map_camera_tests: all passed\n");
    return 0;
}
