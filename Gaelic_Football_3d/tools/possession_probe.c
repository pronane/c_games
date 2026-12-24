/* possession_probe.c - what ball carriers do in AI-vs-AI matches (#1050).
 *
 * Runs seeded matches with the match recorder's set-up (newMatch() in src/main.c, both sides
 * CPU, 60 Hz) and prints how carriers spend open-play possession and how they part with the
 * ball. Same seed and build give the same numbers. No renderer needed.
 *
 *   possession_probe [--seeds N] [--seconds S] [--check]
 *
 * --check exits 1 if a target below is missed. Targets come from the measurements on #1050 and
 * are proposals until the owner confirms them.
 */
#include "game.h"
#include "gaa_kernel.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TICK (1.0f / 60.0f)
#define STILL_MPS 0.10f

typedef struct Stats {
    long held, open, still, slow, still_busy, still_shape, still_free;
    long possessions, runs_over_12m;
    double carried_m, arc_s;
    int solos, bounces, handpasses, kicks, shots, set_kicks, overcarry, illegal_bounce;
    int fouls, tackles, turnovers, spills, scores, wides, passes, completed, saves, twos, arcs, arc_gives, shooting, max_steps, swings;
} Stats;

static Stats *live;

static void on_release(const GameState *g, int team, int player, int action, void *user)
{
    const GamePlayer *p = &g->players[team][player];
    (void)user;
    if (action == GAME_ACT_HANDPASS) live->handpasses++;
    else if (action == GAME_ACT_KICK) live->kicks++;
    else live->set_kicks++;
    if (p->action == action && live->shooting) live->shots++;
    live->shooting = 0;
}

/* Keep in step with newMatch() + runMatchRecording(). */
static void start(GameState *g, unsigned seed)
{
    GaaMatchSettings settings;
    gaa_match_settings_default(&settings);
    game_apply_canonical_action_timing();
    game_init(g);
    game_set_teams(g, 0, 1, 9);
    g->enforce_three_v_three = 1;
    g->ai_support = 1;
    g->tactical_ai = 1;
    game_set_tactical_shape(g, 0, GAME_TACTIC_TRADITIONAL);
    game_set_tactical_shape(g, 1, GAME_TACTIC_HIGH_PRESS);
    g->use_role_profiles = 1;
    g->two_v_two_throw_in = 1;
    g->keeper_sweeper = 1;
    g->shoulder_barge = 1;
    g->advantage_enabled = 1;
    g->throw_in_enforce = 1;
    g->extra_time_enabled = 1;
    g->auto_subs_enabled = 1;
    game_apply_match_settings(g, &settings);
    game_set_wind(g, settings.wind ? 1.6f : 0.0f, settings.wind ? 1.1f : 0.0f);
    g->on_release = on_release;
    g->sin_bin_seconds = gaa_sin_bin_real_seconds(gaa_profile_gaelic());
    g->dissent_chance = settings.referee_strictness == 0 ? 0.02f :
                        settings.referee_strictness == 2 ? 0.12f : 0.05f;
    game_start_half(g, 1);
    g->rng = seed;
}

static void run(unsigned seed, int ticks, Stats *s, int trace)
{
    static GameState g;
    int t, last_team = -1, last_player = -1, last_action = 0, last_holder_team = -1, pass_from = -1, was_arc = 0, holding = 0;
    float px = 0, pz = 0, last_time = 0, run_m = 0;
    GameEvent last_event = GAME_EVENT_NONE;
    memset(s, 0, sizeof *s);
    live = s;
    start(&g, seed);
    for (t = 0; t < ticks; t++) {
        game_update_two(&g, NULL, NULL, TICK);
        if (trace)
            printf("%d %d %d %d %d %d %u\n", t + 1, (int)(g.ball.x * 1000.0f), (int)(g.ball.z * 1000.0f),
                   (int)(g.ball.height * 1000.0f), g.ball_team, g.ball_player, (unsigned)game_state_hash(&g));
        if (g.event != GAME_EVENT_NONE && (g.event != last_event || g.event_time > last_time + 0.05f)) {
            switch (g.event) {
            case GAME_EVENT_FOUR_STEPS: s->overcarry++; break;
            case GAME_EVENT_ILLEGAL_BOUNCE: s->illegal_bounce++; break;
            case GAME_EVENT_TACKLE: s->tackles++; break;
            case GAME_EVENT_SHOULDER_BARGE: s->spills++; break;
            case GAME_EVENT_FREE: case GAME_EVENT_FOUL_TACKLE:
            case GAME_EVENT_TACKLE_BEHIND: case GAME_EVENT_TACKLE_SHOULDER: s->fouls++; break;
            case GAME_EVENT_POINT: case GAME_EVENT_GOAL: case GAME_EVENT_TWO_POINT: s->scores++; break;
            case GAME_EVENT_WIDE: s->wides++; break;
            case GAME_EVENT_KEEPER_SAVE: s->saves++; break;
            default: break;
            }
        }
        for (int k = 0; k < 2 * GAME_TEAM_SIZE; k++) {
            const GamePlayer *p = &g.players[k / GAME_TEAM_SIZE][k % GAME_TEAM_SIZE];
            s->swings += p->action == GAME_ACT_TACKLE && p->action_time == 0.0f;
        }
        if (g.arc_time > 0.0f) { s->arc_s += TICK; if (!was_arc) s->arcs++; }
        s->arc_gives += was_arc && holding && g.ball_team < 0 && g.last_release_team == g.arc_team && g.arc_time > 0.0f;
        was_arc = g.arc_time > 0.0f;
        holding = g.ball_team >= 0;
        if (g.event == GAME_EVENT_TWO_POINT && last_event != g.event) s->twos++;
        last_event = g.event;
        last_time = g.event_time;
        if (g.ball_team >= 0 && g.ball_player >= 0) {
            const GamePlayer *c = &g.players[g.ball_team][g.ball_player];
            int same = g.ball_team == last_team && g.ball_player == last_player;
            int set_play = g.restart_pending || c->action == GAME_ACT_KICKOUT ||
                           c->action == GAME_ACT_FREE_KICK || c->action == GAME_ACT_GROUND_KICK;
            s->held++;
            if (!same) {
                s->possessions++;
                run_m = 0;
                if (last_holder_team >= 0 && last_holder_team != g.ball_team) s->turnovers++;
                if (pass_from >= 0) { s->passes++; s->completed += pass_from == g.ball_team; }
                last_action = 0;
            }
            if (c->action == GAME_ACT_SOLO && (last_action != GAME_ACT_SOLO)) s->solos++;
            if (c->action == GAME_ACT_BOUNCE && (last_action != GAME_ACT_BOUNCE)) s->bounces++;
            if (last_action != c->action && (c->action == GAME_ACT_KICK || c->action == GAME_ACT_HANDPASS))
                s->shooting = c->ai_intent == GAME_AI_SHOOT;
            if (g.steps_carried > s->max_steps) s->max_steps = g.steps_carried;
            last_action = c->action;
            if (!set_play && same) {
                float d = sqrtf((c->x - px) * (c->x - px) + (c->z - pz) * (c->z - pz));
                float v = d / TICK, before = run_m;
                if (v > 14.0f) d = 0;     /* restart placement, not running */
                run_m += d;
                s->carried_m += d;
                if (before < 12.0f && run_m >= 12.0f) s->runs_over_12m++;
                s->open++;
                if (v < 2.0f) s->slow++;
                if (v < STILL_MPS) {
                    s->still++;
                    if (c->action != GAME_ACT_NONE) s->still_busy++;
                    else if (c->ai_intent == GAME_AI_CARRY_HOLD_HALF) s->still_shape++;
                    else s->still_free++;
                }
            }
            last_team = last_holder_team = g.ball_team;
            last_player = g.ball_player;
            pass_from = -1;
            px = c->x; pz = c->z;
        } else {
            if (last_team >= 0 && g.ball.in_flight && g.last_release_team == last_team) pass_from = last_team;
            last_team = last_player = -1;
        }
    }
}

int main(int argc, char **argv)
{
    int seeds = 10, seconds = 120, check = 0, trace = 0, i;
    unsigned base = 424242u;
    Stats sum = { 0 };
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--seeds") && i + 1 < argc) seeds = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--seconds") && i + 1 < argc) seconds = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--seed") && i + 1 < argc) base = (unsigned)atoi(argv[++i]);
        else if (!strcmp(argv[i], "--check")) check = 1;
        else if (!strcmp(argv[i], "--trace")) trace = 1, seeds = 1;
        else { fprintf(stderr, "usage: possession_probe [--seeds N] [--seconds S] [--seed BASE] [--check] [--trace]\n"); return 2; }
    }
    if (seeds < 1 || seconds < 1) return 2;
    if (!trace)
        printf("%-8s %6s %6s %6s %6s %6s %6s %6s %6s %6s %6s %6s %6s %6s %6s\n", "seed", "open_s", "still%", "slow%",
               "hold_s", "solo", "bounce", "hand", "kick", "shot", "score", "wide", "tackle", "foul", "over4");
    for (i = 0; i < seeds; i++) {
        Stats s;
        run(base + (unsigned)i * 7919u, seconds * 60, &s, trace);
        if (!trace)
            printf("%-8u %6.1f %6.1f %6.1f %6.2f %6d %6d %6d %6d %6d %6d %6d %6d %6d %6d\n", base + (unsigned)i * 7919u,
                   s.open * TICK, 100.0 * s.still / (s.open ? s.open : 1), 100.0 * s.slow / (s.open ? s.open : 1),
                   s.open * TICK / (s.possessions ? s.possessions : 1), s.solos, s.bounces, s.handpasses, s.kicks,
                   s.shots, s.scores, s.wides, s.tackles, s.fouls, s.overcarry);
#define ADD(f) sum.f += s.f
        ADD(held); ADD(open); ADD(still); ADD(slow); ADD(still_busy); ADD(still_shape); ADD(still_free);
        ADD(possessions); ADD(runs_over_12m); ADD(carried_m); ADD(solos); ADD(bounces); ADD(handpasses); ADD(kicks);
        ADD(shots); ADD(set_kicks); ADD(overcarry); ADD(illegal_bounce); ADD(fouls); ADD(tackles); ADD(turnovers);
        ADD(twos); ADD(arcs); ADD(arc_gives); ADD(arc_s); ADD(spills); ADD(swings); if (s.max_steps > sum.max_steps) sum.max_steps = s.max_steps; ADD(scores); ADD(wides); ADD(passes); ADD(completed); ADD(saves);
    }
    if (trace) return 0;
    {
        double open = sum.open ? sum.open : 1, still = 100.0 * sum.still / open;
        int bad = 0;
        printf("TOTAL %d matches x %d s\n", seeds, seconds);
        printf("  open-play held %.1f s of %.1f s held; still %.1f%% (in an action %.1f%%, holding 3v3 shape %.1f%%, no reason %.1f%%); under 2 m/s %.1f%%\n",
               sum.open * TICK, sum.held * TICK, still, 100.0 * sum.still_busy / open, 100.0 * sum.still_shape / open,
               100.0 * sum.still_free / open, 100.0 * sum.slow / open);
        printf("  per possession: %.2f s, %.1f m; runs over 12 m: %ld; possessions %ld; turnovers %d\n",
               sum.open * TICK / (sum.possessions ? sum.possessions : 1),
               sum.carried_m / (sum.possessions ? sum.possessions : 1), sum.runs_over_12m, sum.possessions, sum.turnovers);
        printf("  solos %d, bounces %d, hand-passes %d, kicks %d (of all, shots %d), set-play kicks %d\n",
               sum.solos, sum.bounces, sum.handpasses, sum.kicks, sum.shots, sum.set_kicks);
        printf("  releases kept by own side %d/%d; tackles tried %d, ball won %d, spills %d, fouls %d, most steps %d, four-step frees %d, illegal bounces %d, scores %d, wides %d, saves %d\n",
               sum.completed, sum.passes, sum.swings, sum.tackles, sum.spills, sum.fouls, sum.max_steps, sum.overcarry, sum.illegal_bounce, sum.scores, sum.wides, sum.saves);
        printf("  spells around the arc %d, %.1f s and %.1f passes each; two-pointers %d\n", sum.arcs,
               sum.arc_s / (sum.arcs ? sum.arcs : 1), (double)sum.arc_gives / (sum.arcs ? sum.arcs : 1), sum.twos);
        if (check) {
#define NEED(ok, what) do { if (!(ok)) { printf("  MISSED: %s\n", what); bad = 1; } } while (0)
            NEED(still <= 5.0, "carrier completely still in open play for at most 5% of held time");
            NEED(sum.handpasses > sum.kicks - sum.shots, "hand-passes outnumber kick-passes");
            NEED(sum.solos >= seeds && sum.bounces >= seeds, "at least one solo and one bounce per match");
            NEED(sum.overcarry == 0 && sum.illegal_bounce == 0, "CPU carriers never overcarry or double-bounce");
            NEED(sum.arcs >= seeds && sum.arc_s >= 4.0 * sum.arcs && sum.arc_gives >= 1.5 * sum.arcs,
                 "against a set defence the ball is worked around the arc: 4 s and 1.5 passes a spell or more");
            if (!bad) printf("  all #1050 targets met\n");
        }
        return bad;
    }
}
