/* kick_pass_probe.c - what becomes of open-play kick-passes in AI-vs-AI matches (#1188, #693).
 *
 * Same set-up as newMatch(). Follows each kick-pass from the boot to whoever has it next: the side that
 * kicked it or the other one, in the air or off the ground. Shots, frees and kick-outs are left out.
 *
 *   kick_pass_probe [--check]
 *
 * The limits are set from what the game did when they were written, not from match statistics.
 */
#include "game.h"
#include "gaa_kernel.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

enum { SEEDS = 40, TICKS = 4 * 60 * 60 };

static int planned[2], kicker, flying;      /* a kick-pass is being struck by this side; one is on its way */

static void on_release(const GameState *g, int team, int player, int action, void *user)
{
    (void)g; (void)user;
    flying = action == GAME_ACT_KICK && planned[team] && player == kicker ? team + 1 : 0;
    planned[team] = 0;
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
    g->use_role_profiles = g->two_v_two_throw_in = g->keeper_sweeper = g->shoulder_barge = 1;
    g->advantage_enabled = g->throw_in_enforce = g->auto_subs_enabled = 1;
    game_apply_match_settings(g, &settings);
    game_set_wind(g, settings.wind ? 1.6f : 0.0f, settings.wind ? 1.1f : 0.0f);
    g->on_release = on_release;
    game_start_half(g, 1);
    g->rng = seed;
}

int main(int argc, char **argv)
{
    int check = argc > 1 && !strcmp(argv[1], "--check"), seed, t, k, bad = 0;
    int kicks = 0, caught = 0, gathered = 0, cut_out = 0, lost = 0, dead = 0, kept;
    for (seed = 0; seed < SEEDS; seed++) {
        static GameState g;
        int bounced = 0;
        start(&g, 424242u + (unsigned)seed * 7919u);
        planned[0] = planned[1] = flying = 0;
        for (t = 0; t < TICKS; t++) {
            int was = flying;
            game_update_two(&g, NULL, NULL, 1.0f / 60.0f);
            for (k = 0; k < 2 * GAME_TEAM_SIZE; k++) {
                const GamePlayer *p = &g.players[k / GAME_TEAM_SIZE][k % GAME_TEAM_SIZE];
                if (p->action != GAME_ACT_KICK || p->action_released || p->ai_intent != GAME_AI_KICKPASS) continue;
                planned[k / GAME_TEAM_SIZE] = 1;
                kicker = k % GAME_TEAM_SIZE;
            }
            if (!flying) continue;
            if (!was) { kicks++; bounced = 0; continue; }
            if (g.ball_team < 0 && g.ball.height < 0.25f && g.ball.velocity_y <= 0.5f) bounced = 1;
            if (g.event == GAME_EVENT_ADVANCED_MARK && g.restart_pending) { caught++; flying = 0; }
            else if (g.restart_pending) { dead++; flying = 0; }
            else if (g.ball_team >= 0) {
                if (g.ball_team == flying - 1) { if (bounced) gathered++; else caught++; }
                else if (bounced) lost++;
                else cut_out++;
                flying = 0;
            }
        }
    }
    kept = caught + gathered;
    printf("%d matches x %d s: %d kick-passes, %d kept (%.0f%%): %d caught in the air, %d off the ground; "
           "%d cut out, %d lost off the ground, %d dead\n", SEEDS, TICKS / 60, kicks, kept,
           100.0 * kept / (kicks ? kicks : 1), caught, gathered, cut_out, lost, dead);
    if (kicks < 3 * SEEDS) bad = printf("FAIL: hardly any kick-passes\n");
    if (kept * 10 < kicks * 6) bad = printf("FAIL: too few kick-passes find a man\n");
    if (caught * 2 < kicks) bad = printf("FAIL: receivers let the ball bounce past them\n");
    return check && bad ? 1 : 0;
}
