/* #989: cross-runner trace of the exact ai_match_ab setup; observational only.
 * Hash covers the fields in game_state_hash, not the complete simulation.
 * Run from Gaelic_Football_3d so the same model path is used as ai_match_ab.
 */
#include "game.h"
#include "ai_adapter.h"
#include "gaa_kernel.h"
#include "gaa_netplay.h"
#include <inttypes.h>
#include <math.h>
#include <stdio.h>

/* First differing player groups observed in run 50319337516. These fixed
 * snapshots are follow-up evidence, not an adaptive earliest-difference gate. */
typedef struct { int mode; unsigned seed; int tick, team, player; } Snapshot;
static const Snapshot snapshots[] = {
    {0, 11741u, 979, 1, 10},
    {1, 3822u, 2431, 1, 13}, {1, 19660u, 807, 0, 2}, {1, 27579u, 2596, 0, 7},
    {2, 3822u, 3248, 0, 0},
    {2, 27579u, 1525, 0, 4}, {2, 27579u, 1525, 0, 9},
    {2, 27579u, 1526, 0, 4}, {2, 27579u, 1526, 0, 9}
};

#ifdef GA_AI_CHASER_PROBE
static FILE *chaser_log, *history_log, *clearance_log;
static int probe_mode, probe_tick;
static unsigned probe_seed;

void ga_ai_chaser_observe(const GameState *game, int team, int player,
                          float target_x, float target_z, float distance,
                          int previous, float previous_distance)
{
    if (!chaser_log || probe_mode != AI_ML_MODE_HYBRID || probe_seed != 27579u ||
        probe_tick != 1526 || team != 0) return;
    const GamePlayer *p = &game->players[team][player];
    fprintf(chaser_log, "%d,%a,%a,%a,%a,%a,%d,%a,%d\n", player,
            (double)p->x, (double)p->z, (double)target_x, (double)target_z,
            (double)distance, previous, (double)previous_distance, distance < previous_distance);
}

void ga_ai_clearance_observe(const GameState *game, int team, int player,
                             float cx, float cz, float px, float pz,
                             float radius, int pushed, float nx, float nz)
{
    float dx, dz, distance, angle, cosine, sine, radial, raw_x, raw_z;
    float unit_x, unit_z, vector_raw_x, vector_raw_z, replay_x, replay_z;
    int replay_pushed, replay_matches_actual;
    if (!clearance_log || probe_mode != AI_ML_MODE_HYBRID || probe_seed != 27579u ||
        !((probe_tick == 900 && team == 0 && player == 2) ||
          (probe_tick == 1483 && team == 0 && player == 9))) return;
    /* Record the libm intermediates as a diagnostic reference. Production may
     * use portable math instead, so these values are not a replay oracle. */
    dx = px - cx;
    dz = pz - cz;
    distance = sqrtf(dx * dx + dz * dz);
    angle = distance > 0.01f ? atan2f(dz, dx) : 0.0f;
    cosine = cosf(angle);
    sine = sinf(angle);
    radial = radius + 1.0f;
    raw_x = cx + cosine * radial;
    raw_z = cz + sine * radial;
    /* Candidate only: normalize the already-recorded displacement vector
     * instead of routing it through atan2f/cosf/sinf. Keep production untouched. */
    if (distance > 0.01f) {
        unit_x = dx / distance;
        unit_z = dz / distance;
    } else {
        unit_x = 1.0f;
        unit_z = 0.0f;
    }
    vector_raw_x = cx + unit_x * radial;
    vector_raw_z = cz + unit_z * radial;
    /* clear_radius uses gaa_profile_gaelic through sport_profile(). Call the
     * production kernel itself: duplicating its transcendental implementation
     * here would silently stale when that kernel changes. */
    replay_x = px;
    replay_z = pz;
    replay_pushed = gaa_clearance_push(gaa_profile_gaelic(), cx, cz, px, pz,
                                       radius, &replay_x, &replay_z);
    replay_matches_actual = replay_pushed == pushed && replay_x == nx && replay_z == nz;
    fprintf(clearance_log,
            "%d,%d,%d,%d,%d,%d,%a,%a,%a,%a,%a,%d,%a,%a,%a,%a,%a,%a,%a,%a,%a,%a,%a,%a,%a,%a,%d\n",
            probe_tick, game->restart_type, (int)game->event, game->restart_pending,
            team, player, (double)cx, (double)cz, (double)px, (double)pz,
            (double)radius, pushed, (double)dx, (double)dz, (double)distance,
            (double)angle, (double)cosine, (double)sine, (double)raw_x, (double)raw_z,
            (double)unit_x, (double)unit_z, (double)vector_raw_x, (double)vector_raw_z,
            (double)nx, (double)nz, replay_matches_actual);
}
#endif

int main(int argc, char **argv)
{
    static const char *const names[] = {"rule", "learned", "hybrid"};
    AiMlModel model;
    FILE *details = NULL;
#ifdef GA_AI_CHASER_PROBE
    if (argc != 5) { fputs("usage: gaelic_ai_trace snapshots.csv chasers.csv history.csv clearance.csv\n", stderr); return 2; }
    chaser_log = fopen(argv[2], "w");
    history_log = fopen(argv[3], "w");
    clearance_log = fopen(argv[4], "w");
    if (!chaser_log || !history_log || !clearance_log) { perror("diagnostic file"); return 1; }
    fputs("player,x,z,target_x,target_z,distance2,previous_player,previous_distance2,selected\n", chaser_log);
    fputs("tick,team,player,x,z,facing_x,facing_z,movement,jump_time,action,action_time,action_released,release_dx,release_dz,release_speed,release_lift,release_curve,release_event,tackle_cooldown,yellow,black,off,sin_bin,fouls_committed,stamina,stumble_time,shielding,give_and_go_time,ai_intent,ball_team,ball_player,ball_x,ball_z,ball_height,rng,event,target_x,target_z\n", history_log);
    fputs("tick,restart_type,event,restart_pending,team,player,cx,cz,px,pz,radius,pushed,dx,dz,distance,angle,cos_angle,sin_angle,raw_x,raw_z,unit_x,unit_z,vector_raw_x,vector_raw_z,out_x,out_z,replay_matches_actual\n", clearance_log);
#else
    if (argc > 2) { fputs("usage: gaelic_ai_trace [snapshots.csv]\n", stderr); return 2; }
#endif
    if (argc >= 2) {
        details = fopen(argv[1], "w");
        if (!details) { perror("snapshot file"); return 1; }
        fputs("mode,seed,tick,team,player,hash,x,z,facing_x,facing_z,stamina,action,action_time,off,movement,stumble_time,ai_intent,carrier_x,carrier_z,carrier_dist2\n", details);
    }
    if (!ai_ml_load("../shared/sports_core/models/tactical_v1.aai", &model)) {
        fputs("model load failed\n", stderr);
        return 1;
    }
    puts("mode,seed,tick,hash,ball_team,ball_player,ball_x,ball_z,ball_height,rng,event,players");
    for (int m = 0; m < 3; ++m) {
        for (int match = 0; match < 4; ++match) {
            GameState game;
            unsigned seed = 3822u + (unsigned)match * 7919u;
            game_init(&game);
            game.rng = seed;
            game.team_selected[0] = 9;
            game.team_selected[1] = 10;
            game.selected_player = 9;
            game.tactical_ai = 1;
            ga_ai_matcher(m == AI_ML_MODE_RULE ? NULL : &model, (AiMlMode)m);
            for (int tick = 1; tick <= 3600; ++tick) {
#ifdef GA_AI_CHASER_PROBE
                probe_mode = m;
                probe_seed = seed;
                probe_tick = tick;
#endif
                game_update_two(&game, NULL, NULL, 1.0f / 60.0f);
#ifdef GA_AI_CHASER_PROBE
                if (history_log && m == AI_ML_MODE_HYBRID && seed == 27579u && tick <= 1526) {
                    float tx = game.ball.x, tz = game.ball.z;
                    if (game.ball_team >= 0 && game.ball_team < 2 &&
                        game.ball_player >= 0 && game.ball_player < GAME_TEAM_SIZE) {
                        const GamePlayer *carrier = &game.players[game.ball_team][game.ball_player];
                        tx = carrier->x;
                        tz = carrier->z;
                    }
                    for (int team = 0; team < 2; ++team) {
                        for (int player = 0; player < GAME_TEAM_SIZE; ++player) {
                            const GamePlayer *p = &game.players[team][player];
                            fprintf(history_log,
                                    "%d,%d,%d,%a,%a,%a,%a,%a,%a,%d,%a,%d,%a,%a,%a,%a,%a,%d,%a,%d,%d,%d,%a,%d,%a,%a,%d,%a,%d,%d,%d,%a,%a,%a,%" PRIu32 ",%d,%a,%a\n",
                                    tick, team, player, (double)p->x, (double)p->z,
                                    (double)p->facing_x, (double)p->facing_z,
                                    (double)p->movement, (double)p->jump_time, (int)p->action,
                                    (double)p->action_time, p->action_released,
                                    (double)p->release_dx, (double)p->release_dz,
                                    (double)p->release_speed, (double)p->release_lift,
                                    (double)p->release_curve, p->release_event,
                                    (double)p->tackle_cooldown, p->yellow, p->black, p->off,
                                    (double)p->sin_bin, p->fouls_committed, (double)p->stamina,
                                    (double)p->stumble_time, p->shielding,
                                    (double)p->give_and_go_time, p->ai_intent,
                                    game.ball_team, game.ball_player, (double)game.ball.x,
                                    (double)game.ball.z, (double)game.ball.height,
                                    (uint32_t)game.rng, (int)game.event, (double)tx, (double)tz);
                        }
                    }
                }
#endif
                if (details) {
                    for (size_t s = 0; s < sizeof snapshots / sizeof snapshots[0]; ++s) {
                        const Snapshot *target = &snapshots[s];
                        if (target->mode == m && target->seed == seed && target->tick == tick) {
                            const GamePlayer *p = &game.players[target->team][target->player];
                            float cx = game.ball.x, cz = game.ball.z;
                            if (game.ball_team >= 0 && game.ball_team < 2 &&
                                game.ball_player >= 0 && game.ball_player < GAME_TEAM_SIZE) {
                                const GamePlayer *carrier = &game.players[game.ball_team][game.ball_player];
                                cx = carrier->x;
                                cz = carrier->z;
                            }
                            float dx = p->x - cx, dz = p->z - cz;
                            fprintf(details, "%s,%u,%d,%d,%d,%08" PRIx32 ",%a,%a,%a,%a,%a,%d,%a,%d,%a,%a,%d,%a,%a,%a\n",
                                    names[m], seed, tick, target->team, target->player, game_state_hash(&game),
                                    (double)p->x, (double)p->z, (double)p->facing_x, (double)p->facing_z,
                                    (double)p->stamina, (int)p->action, (double)p->action_time, p->off,
                                    (double)p->movement, (double)p->stumble_time, p->ai_intent,
                                    (double)cx, (double)cz, (double)(dx * dx + dz * dz));
                        }
                    }
                }
                printf("%s,%u,%d,%08" PRIx32 ",%d,%d,%a,%a,%a,%" PRIu32 ",%d,",
                       names[m], seed, tick, game_state_hash(&game), game.ball_team,
                       game.ball_player, (double)game.ball.x, (double)game.ball.z,
                       (double)game.ball.height, (uint32_t)game.rng, (int)game.event);
                /* Same quantised fields as game_state_hash, grouped per player.
                 * These fingerprints are diagnostic and may collide too. */
                for (int team = 0; team < 2; ++team) {
                    for (int player = 0; player < GAME_TEAM_SIZE; ++player) {
                        const GamePlayer *p = &game.players[team][player];
                        uint32_t h = 2166136261u;
                        h = gaa_fnv_f32(h, p->x);
                        h = gaa_fnv_f32(h, p->z);
                        h = gaa_fnv_f32(h, p->facing_x);
                        h = gaa_fnv_f32(h, p->facing_z);
                        h = gaa_fnv_f32(h, p->stamina);
                        h = gaa_fnv_i32(h, p->action);
                        h = gaa_fnv_f32(h, p->action_time);
                        h = gaa_fnv_i32(h, p->off);
                        printf("%08" PRIx32, h);
                    }
                }
                putchar('\n');
            }
        }
    }
    ga_ai_matcher(NULL, AI_ML_MODE_RULE);
    if (details && fclose(details) != 0) return 1;
#ifdef GA_AI_CHASER_PROBE
    {
        int failed = 0;
        if (fclose(chaser_log) != 0) failed = 1;
        if (fclose(history_log) != 0) failed = 1;
        if (fclose(clearance_log) != 0) failed = 1;
        if (failed) return 1;
    }
#endif
    return ferror(stdout) ? 1 : 0;
}
