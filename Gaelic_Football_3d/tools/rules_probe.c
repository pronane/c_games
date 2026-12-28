/* rules_probe.c - a second referee over whole AI-vs-AI matches: is any playing rule broken without a whistle?
 *
 * It keeps its own count from what happens on the pitch and does not ask the rules engine whether a rule was
 * kept. Numbers are those of the GAA Official Guide Part 2 (March 2026), playing rules of football.
 *
 *   rules_probe [--check] [matches]
 */
#include "game.h"
#include "gaa_kernel.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TICK (1.0f / 60.0f)
#define LONG GAME_PITCH_LENGTH
#define WIDE GAME_PITCH_WIDTH

enum { STEPS, BOUNCES, KICK_OUT_ROOM, FREE_ROOM, KICK_OUT_ARC, KICK_OUT_SPOT, PENALTY_ROOM, KEEPER_LINE, SIDELINE_SPOT,
       FORTY_FIVE_SPOT, TWICE, BACK_PASS, TWO_POINTS, HAND_GOALS, SCORE_VALUE, HALVES, THROW_IN, MARKS, CHANGES, NUMBERS, GROUND_HAND, GROUND_CALL, RULES };
static const char *name[RULES] = {
    "1.4 / 4.1  more than four steps", "1.4 / 4.6  two bounces running", "2.7   a man within 13 m of a kick-out",
    "2.2   a man within 13 m of a free, 45 or sideline", "2.7   own side plays a kick-out inside the arc",
    "2.7   kick-out not from the middle of the 20 m line", "2.4   a man too near at a penalty", "4.15  goalkeeper off his line at a penalty",
    "2.9   sideline kick from inside the field", "2.8   45 not from the 45 m line", "4.21  a set kick played twice by its taker",
    "4.34  goalkeeper takes a pass he may not", "3.1   two points given or refused wrongly", "4.13  goal from the hand",
    "3.1   a score of the wrong value", "2.14  too few men in a half for two seconds", "2.1   more than one from each side at the throw-in",
    "2.12  mark given where there is none", "2.3   too many changes", "2.1   more than fifteen a side",
    "1.2   ball taken off the grass with the hands", "4.5   free for a hand on the ground ball given wrongly" };
static long broken[RULES], seen[RULES];
static unsigned seed_now;
static long tick_now;

static void look(int rule, int wrong)
{
    seen[rule]++;
    if (!wrong) return;
    if (broken[rule]++ < 3) printf("  match %u at %.1f s: %s\n", seed_now, (double)tick_now * TICK, name[rule]);
}

static struct { int team, player, action, restart; float x, z; int others, own; } last;     /* the last release */
static float gap(float ax, float az, float bx, float bz) { return hypotf(ax - bx, az - bz); }
static float to_goal(int team, float x, float z) { return gap(x, z, team == 0 ? LONG : 0.0f, WIDE * 0.5f); }

static struct { int pending, type, team, player; float x, z; } before;

static void on_release(const GameState *g, int team, int player, int action, void *user)
{
    int t, i;
    float bx = before.x, bz = before.z;
    (void)user;
    last.team = team; last.player = player; last.action = action;
    last.restart = before.pending ? before.type : GAME_RESTART_NONE;
    last.x = g->players[team][player].x; last.z = g->players[team][player].z;
    last.others = last.own = 0;
    if (!before.pending || g->shootout_active) return;
    for (t = 0; t < 2; t++)
        for (i = 0; i < GAME_TEAM_SIZE; i++) {
            const GamePlayer *p = &g->players[t][i];
            int near;
            if (p->off || (t == team && i == player)) continue;
            near = gap(p->x, p->z, bx, bz) < 12.8f;
            if (before.type == GAME_RESTART_KICKOUT) look(KICK_OUT_ROOM, near);
            else if (before.type == GAME_RESTART_PENALTY) {
                if (t != team && i == 0) look(KEEPER_LINE, fabsf(p->x - (team == 0 ? LONG : 0.0f)) > 0.6f);
                else look(PENALTY_ROOM, near || fabsf(p->x - (team == 0 ? LONG : 0.0f)) < 19.9f);
            } else look(FREE_ROOM, near && !(t != team && i == game_stands_in(g)));     /* he has been seen: if it hits him it goes on 50 m */
        }
    if (before.type == GAME_RESTART_KICKOUT)
        look(KICK_OUT_SPOT, gap(last.x, last.z, team == 0 ? 20.0f : LONG - 20.0f, WIDE * 0.5f) > 1.0f);
    if (before.type == GAME_RESTART_FORTY_FIVE)
        look(FORTY_FIVE_SPOT, fabsf(fabsf(last.x - (team == 0 ? LONG : 0.0f)) - 45.0f) > 1.0f);
    if (before.type == GAME_RESTART_SIDELINE) look(SIDELINE_SPOT, last.z > 0.0f && last.z < WIDE);
}

static void start(GameState *g, unsigned seed)
{
    GaaMatchSettings settings;
    gaa_match_settings_default(&settings);
    game_apply_canonical_action_timing();
    game_init(g);
    game_set_teams(g, 0, 1, 9);
    g->enforce_three_v_three = g->ai_support = g->tactical_ai = 1;
    game_set_tactical_shape(g, 0, GAME_TACTIC_TRADITIONAL);
    game_set_tactical_shape(g, 1, GAME_TACTIC_HIGH_PRESS);
    g->use_role_profiles = g->keeper_sweeper = g->shoulder_barge = 1;
    g->advantage_enabled = g->throw_in_enforce = g->extra_time_enabled = g->auto_subs_enabled = 1;
    game_apply_match_settings(g, &settings);
    game_set_wind(g, settings.wind ? 1.6f : 0.0f, settings.wind ? 1.1f : 0.0f);
    g->sin_bin_seconds = gaa_sin_bin_real_seconds(gaa_profile_gaelic());
    g->dissent_chance = 0.05f;
    g->on_release = on_release;
    game_start_half(g, 1);
    g->rng = seed;
}

static void throw_in(const GameState *g)
{
    int t, i;
    for (t = 0; t < 2; t++) {
        int middle = 0, wrong = 0;
        for (i = 0; i < GAME_TEAM_SIZE; i++) {
            const GamePlayer *p = &g->players[t][i];
            if (p->off) continue;
            if (gap(p->x, p->z, LONG * 0.5f, WIDE * 0.5f) < 5.0f) middle++;
            else wrong += p->x > 45.5f && p->x < LONG - 45.5f && p->z > 2.0f && p->z < WIDE - 2.0f;
        }
        look(THROW_IN, middle != 1 || wrong);
    }
}

int main(int argc, char **argv)
{
    int check = 0, matches = 12, i, m, bad = 0;
    for (i = 1; i < argc; i++) if (!strcmp(argv[i], "--check")) check = 1; else matches = atoi(argv[i]);
    for (m = 0; m < matches; m++) {
        static GameState g;
        float clock = 0.0f, short_of[2] = { 0, 0 };
        int points[2] = { 0, 0 }, goals[2] = { 0, 0 }, bounced = 0, action = 0, holder = -1, grass = 0, t, touched_by_mate = 0, by_defender = 0;
        seed_now = ((unsigned)m + 1u) * 2654435761u;
        memset(&last, 0, sizeof last);
        last.team = last.player = -1;
        start(&g, seed_now);
        throw_in(&g);
        for (tick_now = 0; tick_now < 60L * 60 * 40; tick_now++) {
            int was_team = g.ball_team, was_event = (int)g.event, half = g.half, now, low, lifting, square, held, lying;
            float was_event_time = g.event_time, period = gaa_period_seconds(gaa_profile_gaelic(), g.half);
            before.pending = g.restart_pending; before.type = g.restart_type;
            low = g.ball_team < 0 && g.ball.height <= 0.16f && !g.restart_pending;
            if (g.restart_pending || g.ball_team >= 0) grass = 0;
            else if (g.pickup_team < 0) grass = low || (grass && g.ball.height < 0.25f);      /* until it is kicked or bounces up off it (25 cm: owner, 28 Dec) */
            held = g.scramble_time > 0.0f ? g.scramble_held : 0; lying = g.scramble_team;
            lifting = g.pickup_team * GAME_TEAM_SIZE + g.pickup_player;
            before.team = g.ball_team; before.player = g.ball_player; before.x = g.ball.x; before.z = g.ball.z;
            game_update_two(&g, NULL, NULL, TICK);
            if (g.shootout_active) break;           /* penalties have their own test */
            now = g.ball_team >= 0 ? g.ball_team * GAME_TEAM_SIZE + g.ball_player : -1;
            if (now != holder) { bounced = 0; action = 0; }
            /* On the grass it is for the feet: nobody has it in his hands until he has lifted it with his boot, bar a goalkeeper
             * in his own small rectangle. */
            if (grass && now >= 0 && !g.restart_pending) {
                const GamePlayer *c = &g.players[g.ball_team][g.ball_player];
                square = g.ball_player == 0 && fabsf(c->z - WIDE * 0.5f) <= 7.0f && (g.ball_team == 0 ? c->x <= 4.5f : c->x >= LONG - 4.5f);
                look(GROUND_HAND, lifting != now && !square);
            }
            /* And the whistle for it: a free against the man who did it, who was at the ball, and neither the goalkeeper in his
             * square nor the man who went down with it. */
            if (g.event == GAME_EVENT_GROUND_HAND && was_event != GAME_EVENT_GROUND_HAND) {
                const GamePlayer *o = &g.players[g.ground_hand_team][g.ground_hand_player];
                square = g.ground_hand_player == 0 && fabsf(o->z - WIDE * 0.5f) <= 7.0f && (g.ground_hand_team == 0 ? o->x <= 4.5f : o->x >= LONG - 4.5f);
                look(GROUND_CALL, !g.restart_pending || game_restart_team(&g) != 1 - g.ground_hand_team || square || gap(o->x, o->z, before.x, before.z) > 1.6f ||
                                  (held && lying == g.ground_hand_team && held == g.ground_hand_player + 1));
            }
            if (low && (int)g.event != was_event && g.event == GAME_EVENT_KEEPER_SAVE) {
                const GamePlayer *k = &g.players[g.event_team][0];
                look(GROUND_HAND, fabsf(k->z - WIDE * 0.5f) > 7.0f || (g.event_team == 0 ? k->x > 4.5f : k->x < LONG - 4.5f));
            }
            if (now >= 0 && !g.restart_pending) {
                const GamePlayer *c = &g.players[g.ball_team][g.ball_player];
                look(STEPS, g.steps_carried > 4);
                if (c->action != action && c->action == GAME_ACT_BOUNCE) look(BOUNCES, bounced++ > 0);
                if (c->action != action && c->action == GAME_ACT_SOLO) bounced = 0;
                action = c->action;
                if (now != holder && was_team < 0) {        /* somebody has just taken it */
                    int set = last.restart != GAME_RESTART_NONE && last.restart != GAME_RESTART_THROW_IN;
                    int taker = last.team == g.ball_team && last.player == g.ball_player;
                    if (set && last.team >= 0) look(TWICE, taker && !by_defender && !touched_by_mate);
                    if (last.restart == GAME_RESTART_KICKOUT && g.ball_team == last.team && !by_defender)
                        look(KICK_OUT_ARC, to_goal(1 - last.team, c->x, c->z) < GAME_SCORING_ARC - 0.8f);
                    if (g.ball_player == 0 && g.ball_team == last.team && !by_defender) {
                        float own = g.ball_team == 0 ? 0.0f : LONG;
                        int in = fabsf(c->x - own) <= 13.0f && fabsf(c->z - WIDE * 0.5f) <= 9.5f;
                        int from = fabsf(last.x - own) <= 13.0f && fabsf(last.z - WIDE * 0.5f) <= 9.5f;
                        int away = g.ball_team == 0 ? c->x > LONG * 0.5f : c->x < LONG * 0.5f;
                        look(BACK_PASS, !away && !(in && from));
                    }
                    last.team = -1;     /* that kick or pass is over: what comes loose from here is a new ball */
                    last.restart = GAME_RESTART_NONE;
                }
            }
            holder = now;
            if (g.ball_team < 0 && (int)g.event == GAME_EVENT_BREAKING_BALL && (was_event != (int)g.event || g.event_time > was_event_time)) {
                if (g.last_touch_team == last.team) touched_by_mate = 1; else by_defender = 1;
            }
            if (g.event == GAME_EVENT_PALMED && was_event != GAME_EVENT_PALMED) {       /* struck in the air by a team-mate who never had it: a goal is allowed */
                look(HAND_GOALS, was_team >= 0 || g.ball_team >= 0 || g.last_release_team != last.team || g.last_release_player == last.player);
                touched_by_mate = 1;
            }
            if (g.event == GAME_EVENT_KEEPER_SAVE || g.event == GAME_EVENT_POST_HIT) by_defender = 1;
            for (t = 0; t < 2; t++) {
                int dg = g.team_goals[t] - goals[t], dp = g.team_points[t] - points[t], on = 0, k, own = 0, opp = 0, off = 0;
                if (dg || dp) {
                    int far = last.team == t && to_goal(t, last.x, last.z) >= GAME_SCORING_ARC && last.action != GAME_ACT_HANDPASS &&
                              last.restart != GAME_RESTART_FORTY_FIVE && !touched_by_mate;
                    look(SCORE_VALUE, dg < 0 || dp < 0 || dg > 1 || dp > 2 || (dg && dp));
                    if (dp) look(TWO_POINTS, fabsf(to_goal(t, last.x, last.z) - GAME_SCORING_ARC) > 0.7f && (dp == 2) != far);
                    if (dg) look(HAND_GOALS, last.action == GAME_ACT_HANDPASS && last.team == t && !by_defender && !touched_by_mate);
                    goals[t] = g.team_goals[t]; points[t] = g.team_points[t];
                }
                for (k = 0; k < GAME_TEAM_SIZE; k++) {
                    const GamePlayer *p = &g.players[t][k];
                    float in = t == 0 ? LONG * 0.5f - p->x : p->x - LONG * 0.5f;
                    if (p->off) { off++; continue; }
                    on++;
                    own += in > -4.0f;
                    opp += k > 0 && in < 4.0f;
                }
                look(NUMBERS, on > 15);
                look(CHANGES, g.subs_used[t] > 5);
                if (g.restart_pending || g.restart_type == GAME_RESTART_THROW_IN || off) short_of[t] = 0.0f;
                else {
                    short_of[t] = own < 4 || opp < 3 ? short_of[t] + TICK : 0.0f;
                    look(HALVES, short_of[t] > 2.0f);
                }
            }
            if ((int)g.event != was_event && (g.event == GAME_EVENT_ADVANCED_MARK || g.event == GAME_EVENT_KICKOUT_MARK)) {
                float own_end = last.team == 0 ? 0.0f : LONG, opp_end = LONG - own_end;
                if (g.event == GAME_EVENT_KICKOUT_MARK) look(MARKS, last.restart != GAME_RESTART_KICKOUT || fabsf(g.ball.x - own_end) < 44.0f);
                else look(MARKS, last.action == GAME_ACT_HANDPASS || by_defender || touched_by_mate ||
                                 fabsf(last.x - opp_end) < 44.5f || fabsf(g.ball.x - opp_end) > 20.6f);
            }
            if (was_team >= 0 && g.ball_team < 0) touched_by_mate = by_defender = 0;
            clock += TICK;
            if (clock < period || game_play_to_finish(&g)) continue;
            clock = 0.0f;
            if (half == 1) game_start_half(&g, 2);
            else if (half == 2 && game_is_level(&g)) game_start_extra_time(&g, 1);
            else if (half == 3) game_start_extra_time(&g, 2);
            else break;
            throw_in(&g);
        }
    }
    printf("%d matches\n%-55s %9s %7s\n", matches, "rule", "looked at", "broken");
    for (i = 0; i < RULES; i++) {
        printf("%-55s %9ld %7ld\n", name[i], seen[i], broken[i]);
        bad += broken[i] > 0;
    }
    if (bad) printf("FAIL: %d rules broken without a whistle\n", bad);
    return check && bad ? 1 : 0;
}
