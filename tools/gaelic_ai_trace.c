/* #989: cross-runner trace of the exact ai_match_ab setup; observational only.
 * Hash covers the fields in game_state_hash, not the complete simulation.
 * Run from Gaelic_Football_3d so the same model path is used as ai_match_ab.
 */
#include "game.h"
#include "ai_adapter.h"
#include "gaa_netplay.h"
#include <inttypes.h>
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
static FILE *chaser_log;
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
#endif

int main(int argc, char **argv)
{
    static const char *const names[] = {"rule", "learned", "hybrid"};
    AiMlModel model;
    FILE *details = NULL;
#ifdef GA_AI_CHASER_PROBE
    if (argc != 3) { fputs("usage: gaelic_ai_trace snapshots.csv chasers.csv\n", stderr); return 2; }
    chaser_log = fopen(argv[2], "w");
    if (!chaser_log) { perror("chaser file"); return 1; }
    fputs("player,x,z,target_x,target_z,distance2,previous_player,previous_distance2,selected\n", chaser_log);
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
    if (fclose(chaser_log) != 0) return 1;
#endif
    return ferror(stdout) ? 1 : 0;
}
