/* full_match_probe.c - whole AI-vs-AI matches, throw-in to final whistle, as the game plays them (#698, #1007).
 *
 * Same set-up as newMatch() and the same clock as advanceMatchClock() in src/main.c: two halves, extra time
 * when level, then penalties. No renderer. Every tick is checked for a broken state, a ball or a match that
 * gets stuck, and one side having more men than it may; team shape is sampled twice a second.
 *
 *   full_match_probe [--seeds N] [--check]
 *
 * It shows that a match holds together from start to finish. It says nothing about how it looks.
 */
#include "game.h"
#include "gaa_kernel.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TICK (1.0f / 60.0f)

typedef struct Match {
    int goals[2], points[2], wides, frees, advantage, cards, subs, kickouts, marks, saves, high, ground;
    int halves, shootout, winner, finished, bad_state, outside, too_many;
    long ticks, held, live;
    float stuck;                        /* longest the ball stayed dead and unmoved with nobody to take it */
    double near10, near10_max, support, marked, samples, pairs, goal_side, marking;
    unsigned hash;
} Match;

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
    g->sin_bin_seconds = gaa_sin_bin_real_seconds(gaa_profile_gaelic());
    g->dissent_chance = 0.05f;
    game_start_half(g, 1);
    g->rng = seed;
}

static float gap(const GamePlayer *a, float x, float z) { return hypotf(a->x - x, a->z - z); }

static void shape(const GameState *g, Match *m)
{
    int k, j, crowd = 0;
    for (k = 0; k < 2 * GAME_TEAM_SIZE; k++) crowd += !g->players[k / GAME_TEAM_SIZE][k % GAME_TEAM_SIZE].off &&
        gap(&g->players[k / GAME_TEAM_SIZE][k % GAME_TEAM_SIZE], g->ball.x, g->ball.z) < 10.0f;
    m->samples++;
    m->near10 += crowd;
    if (crowd > m->near10_max) m->near10_max = crowd;
    if (g->ball_team >= 0 && g->ball_player >= 0) {
        const GamePlayer *c = &g->players[g->ball_team][g->ball_player];
        int options = 0;
        for (k = 1; k < GAME_TEAM_SIZE; k++) {
            const GamePlayer *p = &g->players[g->ball_team][k];
            float d = gap(p, c->x, c->z), man = 1e9f;
            if (p->off || k == g->ball_player) continue;
            options += d > 3.0f && d < 22.0f;
            for (j = 1; j < GAME_TEAM_SIZE; j++)
                if (!g->players[1 - g->ball_team][j].off) man = fminf(man, gap(&g->players[1 - g->ball_team][j], p->x, p->z));
            m->marked += man < 8.0f;
            m->pairs++;
        }
        m->support += options > 0;
        for (k = 1; k < GAME_TEAM_SIZE; k++) {      /* is each marker between his man and the goal? */
            const GamePlayer *p = &g->players[1 - g->ball_team][k];
            const TacticalPlayerObservation *o = &p->tactical_observation;
            if (p->off || p->ai_intent != GAME_AI_MARK_GOALSIDE || o->target_player < 0 || o->target_team != g->ball_team) continue;
            m->marking++;
            m->goal_side += (g->players[o->target_team][o->target_player].x - p->x) * (g->ball_team == 1 ? 1.0f : -1.0f) >= -2.0f;
        }
        m->held++;
    }
}

static void play(unsigned seed, Match *m)
{
    static GameState g;
    GameEvent last = GAME_EVENT_NONE;
    float clock = 0.0f, last_time = 0.0f, dead = 0.0f, bx = 0.0f, bz = 0.0f, fight = 0.0f;
    long t;
    int k;
    memset(m, 0, sizeof *m);
    start(&g, seed);
    m->halves = 1;
    for (t = 0; t < 60L * 60L * 45L; t++) {
        float period = gaa_period_seconds(gaa_profile_gaelic(), g.half);
        int men[2] = { 0, 0 };
        game_update_two(&g, NULL, NULL, TICK);
        if (!isfinite(g.ball.x) || !isfinite(g.ball.z) || !isfinite(g.ball.height) || g.ball.height < -0.01f) m->bad_state++;
        for (k = 0; k < 2 * GAME_TEAM_SIZE; k++) {
            const GamePlayer *p = &g.players[k / GAME_TEAM_SIZE][k % GAME_TEAM_SIZE];
            if (!isfinite(p->x) || !isfinite(p->z) || !isfinite(p->stamina)) m->bad_state++;
            if (p->off) continue;
            men[k / GAME_TEAM_SIZE]++;
            if (p->x < -4.0f || p->x > GAME_PITCH_LENGTH + 4.0f || p->z < -4.0f || p->z > GAME_PITCH_WIDTH + 4.0f) m->outside++;
        }
        if (men[0] > GAME_TEAM_SIZE || men[1] > GAME_TEAM_SIZE) m->too_many++;
        if (g.event != GAME_EVENT_NONE && (g.event != last || g.event_time > last_time + 0.05f)) switch (g.event) {
            case GAME_EVENT_FREE: case GAME_EVENT_FOUL_TACKLE: case GAME_EVENT_TACKLE_BEHIND: case GAME_EVENT_TACKLE_SHOULDER:
            case GAME_EVENT_ADVANTAGE_CALLBACK: m->frees++; break;
            case GAME_EVENT_ADVANTAGE: m->advantage++; break;
            case GAME_EVENT_YELLOW_CARD: case GAME_EVENT_BLACK_CARD: case GAME_EVENT_RED_CARD: m->cards++; break;
            case GAME_EVENT_WIDE: m->wides++; break;
            case GAME_EVENT_SUBSTITUTION: m->subs++; break;
            case GAME_EVENT_KICKOUT_MARK: case GAME_EVENT_ADVANCED_MARK: m->marks++; break;
            case GAME_EVENT_KEEPER_SAVE: m->saves++; break;
            case GAME_EVENT_HIGH_FIELD: case GAME_EVENT_BREAKING_BALL: m->high++; break;
            default: break;
        }
        last = g.event;
        last_time = g.event_time;
        m->ground += g.scramble_time > 0.0f && fight <= 0.0f;
        fight = g.scramble_time;
        if (gap(&(GamePlayer){ .x = g.ball.x, .z = g.ball.z }, bx, bz) > 0.02f || g.ball.in_flight || g.shootout_active) dead = 0.0f;
        else dead += TICK;
        bx = g.ball.x;
        bz = g.ball.z;
        if (dead > m->stuck) m->stuck = dead;
        if (!g.restart_pending && !g.shootout_active) {
            m->live++;
            if (t % 30 == 0 && g.restart_type != GAME_RESTART_THROW_IN) shape(&g, m);
        }
        if (!g.shootout_active) clock += TICK;
        if (!g.shootout_active && clock >= period && !game_play_to_finish(&g)) {
            clock = 0.0f;
            if (g.half == 1) game_start_half(&g, 2);
            else if (g.half == 2 && game_is_level(&g)) game_start_extra_time(&g, 1);
            else if (g.half == 3) game_start_extra_time(&g, 2);
            else if (g.half == 4 && game_is_level(&g)) { game_start_shootout(&g); m->shootout = 1; }
            else { m->finished = 1; break; }
            if (!g.shootout_active) m->halves++;
        }
        if (g.shootout_winner >= 0 && g.shootout_active == 0 && m->shootout) { m->finished = 1; break; }
        if (m->shootout && g.shootout_winner >= 0) { m->finished = 1; break; }
    }
    m->ticks = t;
    for (k = 0; k < 2; k++) { m->goals[k] = g.team_goals[k]; m->points[k] = g.team_points[k]; }
    m->winner = m->shootout ? g.shootout_winner : game_total_score(&g, 0) > game_total_score(&g, 1) ? 0 : 1;
    m->hash = (unsigned)game_state_hash(&g);
}

int main(int argc, char **argv)
{
    int seeds = 12, check = 0, home = 0, calls = 0, i, bad = 0, scores = 0, wides = 0, level = 0, crowd = 0;
    double near10 = 0, support = 0, marked = 0, live = 0, goal_side = 0;
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--seeds") && i + 1 < argc) seeds = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--check")) check = 1;
        else { fprintf(stderr, "usage: full_match_probe [--seeds N] [--check]\n"); return 2; }
    }
    printf("%-10s %-13s %5s %5s %5s %5s %5s %5s %5s %6s %6s %6s %7s\n", "seed", "score", "wides", "frees", "cards", "subs",
           "marks", "high", "fight", "parts", "mins", "live%", "stuck_s");
    for (i = 0; i < seeds; i++) {
        Match m, again;
        unsigned seed = ((unsigned)i + 1u) * 2654435761u;
        char score[32];
        play(seed, &m);
        snprintf(score, sizeof score, "%d-%02d %d-%02d%s", m.goals[0], m.points[0], m.goals[1], m.points[1], m.shootout ? "p" : "");
        printf("%-10u %-13s %5d %5d %5d %5d %5d %5d %5d %6d %6.1f %6.0f %7.1f\n", seed, score, m.wides, m.frees, m.cards, m.subs,
               m.marks, m.high, m.ground, m.halves, (double)m.ticks / 3600.0, 100.0 * (double)m.live / (double)m.ticks, m.stuck);
        if (i == 0) { play(seed, &again); if (again.hash != m.hash) { printf("  not repeatable\n"); bad++; } }
        if (!m.finished) { printf("  never finished\n"); bad++; }
        if (m.bad_state || m.outside || m.too_many) { printf("  broken state %d, off the pitch %d, too many men %d\n", m.bad_state, m.outside, m.too_many); bad++; }
        if (m.stuck > 20.0f) { printf("  play stood still for %.1f s\n", m.stuck); bad++; }
        scores += m.goals[0] + m.points[0] + m.goals[1] + m.points[1];
        wides += m.wides;
        home += m.winner == 0;
        calls += m.frees + m.advantage;
        level += m.halves > 2;
        near10 += m.near10 / m.samples;
        if (m.near10_max > crowd) crowd = (int)m.near10_max;
        support += m.support / (double)(m.held ? m.held : 1);
        marked += m.marked / (m.pairs > 0 ? m.pairs : 1);
        goal_side += m.goal_side / (m.marking > 0 ? m.marking : 1);
        live += (double)m.live / (double)m.ticks;
    }
    printf("%d matches: %.1f scores and %.1f wides each, %d went to extra time, ball live %.0f%% of the time; home won %d; %.1f fouls called or played on\n",
           seeds, (double)scores / seeds, (double)wides / seeds, level, 100.0 * live / seeds, home, (double)calls / seeds);
    printf("shape: %.1f players within 10 m of the ball on average (most %d of 30); the carrier has a man to pass to %.0f%% of the time; "
           "%.0f%% of team-mates have a marker within 8 m; markers are goal-side %.0f%% of the time\n", near10 / seeds, crowd,
           100.0 * support / seeds, 100.0 * marked / seeds, 100.0 * goal_side / seeds);
    if (check && near10 / seeds > 9.0) { printf("FAIL: players swarm to the ball\n"); bad++; }
    if (check && support / seeds < 0.85) { printf("FAIL: the carrier is left alone\n"); bad++; }
    if (check && goal_side / seeds < 0.75) { printf("FAIL: markers trail their men\n"); bad++; }
    if (check && seeds >= 12 && (home * 6 < seeds || (seeds - home) * 6 < seeds)) { printf("FAIL: one side always wins\n"); bad++; }
    if (check && calls < seeds) { printf("FAIL: the referee hardly ever calls a foul\n"); bad++; }
    if (check && scores < 6 * seeds) { printf("FAIL: hardly any scores\n"); bad++; }
    if (bad) { printf("%d problems\n", bad); return check ? 1 : 0; }
    puts("every match ran from throw-in to final whistle");
    return 0;
}
