/* governor_sim_guard_tests.c - #828 acceptance: sim hash unchanged with the
 * frame governor on vs off.
 *
 * The governor is presentation-only (#822 boundary). This proves it at the
 * trajectory level: a full seeded CPU-vs-CPU match is hashed step by step,
 * once with the governor silent and once with a hostile frame stream driving
 * the ladder (step changes + config overlays between sim steps). The hashes
 * must be identical. Nothing here reads governor output for the sim; if a
 * future change leaks presentation into the sim, this catches it.
 */
#include "game.h"
#include "gaa_match_settings.h"
#include "frame_governor.h"

#include <stdio.h>
#include <string.h>

#define HALF_SECONDS 300.0f
#define DT (1.0f / 60.0f)

static unsigned int fnv_bytes(unsigned int h, const void *p, size_t n)
{
    const unsigned char *b = (const unsigned char *)p;
    for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 16777619u; }
    return h;
}

static unsigned int run_match(unsigned int seed, int governor_on)
{
    GameState g;
    memset(&g, 0, sizeof g);
    /* game_set_teams calls game_init - rng/flags/tuning set AFTER it. */
    game_set_teams(&g, (int)(seed % 4), (int)((seed + 3) % 4), 9);
    g.rng = seed;
    g.tactical_ai = 1;
    g.ai_support = 1;
    g.enforce_three_v_three = 1;
    g.keeper_sweeper = 1;
    g.use_role_profiles = 1;
    g.advantage_enabled = 1;
    game_set_tactical_shape(&g, 0, GAME_TACTIC_ZONAL_12);
    game_set_tactical_shape(&g, 1, GAME_TACTIC_ZONAL_12);

    FrameGovernor fgov;
    GaaRenderConfig base = gaa_render_config_for_tier(GAA_RENDER_TIER_BROADCAST);
    GaaRenderConfig cfg = base;
    fg_init(&fgov, FG_STEP_COUNT - 1);
    double t = 0.0;

    unsigned int h = 2166136261u;
    for (int half = 1; half <= 2; half++) {
        game_start_half(&g, half);
        for (float ts = 0.0f; ts < HALF_SECONDS; ts += DT) {
            game_update_two(&g, NULL, NULL, DT);
            if (governor_on) {
                /* hostile stream: frame times wander across the floor so the
                 * ladder actively steps during the match */
                float ms = 28.0f + (float)((int)(ts * 7.0f) % 17);
                if (fg_tick(&fgov, ms, t))
                    gaa_governor_config_for_step(&base, fgov.step, &cfg);
                t += ms / 1000.0;
            }
            h = fnv_bytes(h, &g.ball.x, sizeof g.ball.x);
            h = fnv_bytes(h, &g.ball.height, sizeof g.ball.height);
            h = fnv_bytes(h, &g.ball.z, sizeof g.ball.z);
            h = fnv_bytes(h, g.team_goals, sizeof g.team_goals);
            h = fnv_bytes(h, g.team_points, sizeof g.team_points);
            h = fnv_bytes(h, &g.event, sizeof g.event);
            for (int tm = 0; tm < 2; tm++)
                for (int i = 0; i < GAME_TEAM_SIZE; i++) {
                    h = fnv_bytes(h, &g.players[tm][i].x, sizeof g.players[tm][i].x);
                    h = fnv_bytes(h, &g.players[tm][i].z, sizeof g.players[tm][i].z);
                }
        }
    }
    if (governor_on && fgov.log_count == 0) {
        printf("  note: hostile stream made no step changes (stream too tame)\n");
    }
    return h;
}

int main(void)
{
    int fails = 0;
    for (unsigned seed = 1; seed <= 3; seed++) {
        unsigned int off = run_match(seed, 0);
        unsigned int on = run_match(seed, 1);
        printf("seed %u: gov-off %08x  gov-on %08x  %s\n", seed, off, on,
               off == on ? "match" : "MISMATCH");
        if (off != on) fails++;
    }
    if (fails) {
        printf("Sim-hash guard FAILED (%d seeds differ)\n", fails);
        return 1;
    }
    printf("Sim-hash guard passed: governor on == off.\n");
    return 0;
}
