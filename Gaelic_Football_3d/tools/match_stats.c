/* match_stats.c - our computer-v-computer matches in the terms real Gaelic football is reported in.
 *
 * Whole matches, set up as full_match_probe does. Prints rates and shares next to the real figures: the GAA
 * Games Intelligence Unit's 2026 season analysis (84 championship games) unless marked. A real match is 70
 * minutes and ours is ten, so compare the shares and rates, not the totals. A report, not a gate.
 *
 *   match_stats [--seeds N]
 *
 * A possession runs from one side getting the ball under control until the other side has it, a shot is taken
 * or it is a new ball. Frees won keep it going.
 */
#include "game.h"
#include "gaa_kernel.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TICK (1.0f / 60.0f)
enum { FROM_TURNOVER, FROM_OWN_KICKOUT, FROM_THEIR_KICKOUT, FROM_THROW_IN, ORIGINS };
enum { SHORT, MEDIUM, LONG };

typedef struct Tally { long n, shot, score, value; double seconds, passes; } Tally;

typedef struct MatchStats {
    long matches, shots, scores, goals, goal_tries, twos, two_tries, ones, one_tries, placed, placed_scores, placed_two, placed_two_scores;
    long open_two, open_two_scores, open_one, open_one_scores;
    long hand, kick, frees, kickouts, kept, by_length[3], kept_length[3], turnovers, arc[ORIGINS], length_s[7];
    Tally from[ORIGINS], zone[3];       /* zone: turnovers won in their own, the middle and the other side's part */
    long starts[3], score_from[ORIGINS];
    double third[3], held;
    long lost[4];                       /* a hand-pass, a kick-pass, taken off a man, a free against or out of play */
} MatchStats;

static MatchStats S;

static void add_stats(MatchStats *to, const MatchStats *from)
{
    int i;
#define ADD_FIELD(name) to->name += from->name
    ADD_FIELD(matches); ADD_FIELD(shots); ADD_FIELD(scores); ADD_FIELD(goals); ADD_FIELD(goal_tries);
    ADD_FIELD(twos); ADD_FIELD(two_tries); ADD_FIELD(ones); ADD_FIELD(one_tries); ADD_FIELD(placed);
    ADD_FIELD(placed_scores); ADD_FIELD(placed_two); ADD_FIELD(placed_two_scores); ADD_FIELD(open_two);
    ADD_FIELD(open_two_scores); ADD_FIELD(open_one); ADD_FIELD(open_one_scores); ADD_FIELD(hand);
    ADD_FIELD(kick); ADD_FIELD(frees); ADD_FIELD(kickouts); ADD_FIELD(kept); ADD_FIELD(turnovers); ADD_FIELD(held);
    for (i = 0; i < 3; i++) {
        to->by_length[i] += from->by_length[i]; to->kept_length[i] += from->kept_length[i];
        to->starts[i] += from->starts[i]; to->third[i] += from->third[i];
        to->zone[i].n += from->zone[i].n; to->zone[i].shot += from->zone[i].shot;
        to->zone[i].score += from->zone[i].score; to->zone[i].value += from->zone[i].value;
        to->zone[i].seconds += from->zone[i].seconds; to->zone[i].passes += from->zone[i].passes;
    }
    for (i = 0; i < ORIGINS; i++) {
        to->arc[i] += from->arc[i]; to->score_from[i] += from->score_from[i];
        to->from[i].n += from->from[i].n; to->from[i].shot += from->from[i].shot;
        to->from[i].score += from->from[i].score; to->from[i].value += from->from[i].value;
        to->from[i].seconds += from->from[i].seconds; to->from[i].passes += from->from[i].passes;
    }
    for (i = 0; i < 7; i++) to->length_s[i] += from->length_s[i];
    for (i = 0; i < 4; i++) to->lost[i] += from->lost[i];
}

static int valid_commit(const char *commit)
{
    int i;
    if (!commit || strlen(commit) != 40) return 0;
    for (i = 0; i < 40; i++)
        if (!((commit[i] >= '0' && commit[i] <= '9') || (commit[i] >= 'a' && commit[i] <= 'f'))) return 0;
    return 1;
}

static void json_ratio(FILE *out, double numerator, double denominator)
{
    if (denominator > 0.0) fprintf(out, "%.9g", numerator / denominator);
    else fputs("null", out);
}

static void write_match_json(FILE *out, unsigned seed, const MatchStats *s)
{
    int i;
    double possessions = 0.0, shot_possessions = 0.0, seconds = 0.0, passes = 0.0;
    double kickouts = s->by_length[0] + s->by_length[1] + s->by_length[2];
    for (i = 0; i < ORIGINS; i++) {
        possessions += s->from[i].n;
        shot_possessions += s->from[i].shot;
        seconds += s->from[i].seconds;
        passes += s->from[i].passes;
    }
    fprintf(out, "{\"seed\":%u,\"seconds\":600,\"values\":{", seed);
    fprintf(out, "\"possessions\":%.0f,\"shots\":%ld,\"scores\":%ld,\"goals\":%ld,\"two_pointers\":%ld,\"one_point_scores\":%ld,", possessions, s->shots, s->scores, s->goals, s->twos, s->ones);
    fprintf(out, "\"shot_ending_possession_share\":"); json_ratio(out, shot_possessions, possessions);
    fprintf(out, ",\"turnover_ending_possession_share\":"); json_ratio(out, s->turnovers, possessions);
    fprintf(out, ",\"passes_per_possession\":"); json_ratio(out, passes, possessions);
    fprintf(out, ",\"handpass_to_kickpass_ratio\":"); json_ratio(out, s->hand, s->kick);
    fprintf(out, ",\"shot_conversion\":"); json_ratio(out, s->scores, s->shots);
    fprintf(out, ",\"goal_share_of_scores\":"); json_ratio(out, s->goals, s->scores);
    fprintf(out, ",\"two_point_share_of_scores\":"); json_ratio(out, s->twos, s->scores);
    fprintf(out, ",\"placed_ball_conversion\":"); json_ratio(out, s->placed_scores, s->placed);
    fprintf(out, ",\"frees_per_possession\":"); json_ratio(out, s->frees, possessions);
    fprintf(out, ",\"kickout_retention\":"); json_ratio(out, s->kept, kickouts);
    fprintf(out, ",\"kickout_share\":{\"short\":"); json_ratio(out, s->by_length[SHORT], kickouts);
    fprintf(out, ",\"medium\":"); json_ratio(out, s->by_length[MEDIUM], kickouts);
    fprintf(out, ",\"long\":"); json_ratio(out, s->by_length[LONG], kickouts);
    fprintf(out, "},\"kickout_retention_by_length\":{\"short\":"); json_ratio(out, s->kept_length[SHORT], s->by_length[SHORT]);
    fprintf(out, ",\"medium\":"); json_ratio(out, s->kept_length[MEDIUM], s->by_length[MEDIUM]);
    fprintf(out, ",\"long\":"); json_ratio(out, s->kept_length[LONG], s->by_length[LONG]);
    fprintf(out, "},\"scores_from_kickout_share\":"); json_ratio(out, s->from[FROM_OWN_KICKOUT].score + s->from[FROM_THEIR_KICKOUT].score, s->scores);
    fprintf(out, ",\"possession_duration_seconds_mean\":"); json_ratio(out, seconds, possessions);
    fprintf(out, ",\"territory_possession_start_share\":{\"own_45\":"); json_ratio(out, s->starts[0], possessions);
    fprintf(out, ",\"middle\":"); json_ratio(out, s->starts[1], possessions);
    fprintf(out, ",\"attacking_45\":"); json_ratio(out, s->starts[2], possessions);
    fprintf(out, "},\"middle_territory_live_share\":"); json_ratio(out, s->third[1], s->third[0] + s->third[1] + s->third[2]);
    fprintf(out, ",\"possession_origins\":{\"turnover\":%ld,\"own_kickout\":%ld,\"their_kickout\":%ld,\"throw_in\":%ld}", s->from[FROM_TURNOVER].n, s->from[FROM_OWN_KICKOUT].n, s->from[FROM_THEIR_KICKOUT].n, s->from[FROM_THROW_IN].n);
    fprintf(out, ",\"score_origin_share\":{\"turnover\":"); json_ratio(out, s->from[FROM_TURNOVER].score, s->scores);
    fprintf(out, ",\"kickout\":"); json_ratio(out, s->from[FROM_OWN_KICKOUT].score + s->from[FROM_THEIR_KICKOUT].score, s->scores);
    fprintf(out, ",\"throw_in\":"); json_ratio(out, s->from[FROM_THROW_IN].score, s->scores);
    fprintf(out, "},\"possession_duration_buckets_seconds\":[");
    for (i = 0; i < 7; i++) { if (i) fputc(',', out); fprintf(out, "%ld", s->length_s[i]); }
    fprintf(out, "],\"possession_loss_type_counts\":[");
    for (i = 0; i < 4; i++) { if (i) fputc(',', out); fprintf(out, "%ld", s->lost[i]); }
    fprintf(out, "],\"held_seconds\":%.9g}", s->held);
    fputs("}", out);
}

static struct { int on, team, origin, zone, passes, arc; float seconds; } P;
static struct { int on, team, two, placed, goal_try, origin, zone; float age; } Shot;
static int kickout_team = -1, last_pass = -1, restart_kind, shooting;     /* shooting: he began this kick or fist as a shot */

static int part(int team, float x)          /* 0 their own 45, 1 between the 45s, 2 the other side's 45 */
{
    float up = team == 0 ? x : GAME_PITCH_LENGTH - x;
    return up < 45.0f ? 0 : up < GAME_PITCH_LENGTH - 45.0f ? 1 : 2;
}

static int dead;            /* the ball was out of play in between */
static void close_possession(int shot)
{
    static const float edge[6] = { 10, 20, 30, 40, 50, 60 };
    Tally *t;
    int k = 0;
    if (!P.on) return;
    t = &S.from[P.origin];
    t->n++; t->shot += shot; t->seconds += P.seconds; t->passes += P.passes;
    if (P.origin == FROM_TURNOVER) { t = &S.zone[P.zone]; t->n++; t->shot += shot; t->seconds += P.seconds; t->passes += P.passes; }
    S.starts[P.zone]++;
    S.arc[P.origin] += P.arc;
    S.turnovers += !shot;
    if (!shot) S.lost[last_pass >= 0 ? last_pass : dead ? 3 : 2]++;
    while (k < 6 && P.seconds > edge[k]) k++;
    S.length_s[k]++;
    P.on = 0;
}

static void on_release(const GameState *g, int team, int player, int action, void *user)
{
    float d = game_distance_to_goal(team, g->ball.x, g->ball.z);
    int set = action == GAME_ACT_FREE_KICK || action == GAME_ACT_GROUND_KICK;
    int shot = set ? restart_kind == GAME_RESTART_PENALTY || (d < 48.0f && fabsf(g->ball.z - GAME_PITCH_WIDTH * 0.5f) < 24.0f &&
                                                               restart_kind != GAME_RESTART_SIDELINE)
                   : shooting;
    (void)user;
    (void)player;
    if (g->shootout_active) return;
    if (action == GAME_ACT_KICKOUT) { close_possession(0); if (P.on == 0) S.kickouts++; kickout_team = team; return; }
    if (!shot) {
        if (action == GAME_ACT_HANDPASS) S.hand++; else S.kick++;
        last_pass = action != GAME_ACT_HANDPASS;
        if (P.on && P.team == team) P.passes++;
        return;
    }
    Shot.on = 1; Shot.team = team; Shot.age = 0.0f; Shot.placed = set;
    Shot.two = d >= GAME_SCORING_ARC && !g->kick_no_two && restart_kind != GAME_RESTART_FORTY_FIVE;
    if (!set) Shot.two = d >= GAME_SCORING_ARC;
    Shot.goal_try = restart_kind == GAME_RESTART_PENALTY || (!set && d < 21.0f && g->ball.velocity_y < 6.0f);
    Shot.origin = P.on ? P.origin : FROM_TURNOVER;
    Shot.zone = P.on ? P.zone : 1;
    S.shots++; S.goal_tries += Shot.goal_try;
    if (set) { S.placed++; S.placed_two += Shot.two; } else if (Shot.two) S.open_two++; else S.open_one++;
    close_possession(1);
}

static void scored(const GameState *g)
{
    int value = g->event == GAME_EVENT_GOAL ? 3 : g->event == GAME_EVENT_TWO_POINT ? 2 : 1;
    S.scores++;
    if (value == 3) S.goals++; else if (value == 2) S.twos++; else S.ones++;
    if (!Shot.on) { Shot.origin = FROM_TURNOVER; Shot.zone = 1; }
    S.from[Shot.origin].score++; S.from[Shot.origin].value += value;
    if (Shot.origin == FROM_TURNOVER) { S.zone[Shot.zone].score++; S.zone[Shot.zone].value += value; }
    if (Shot.on) {
        if (Shot.placed) { S.placed_scores++; S.placed_two_scores += Shot.two; }
        else if (Shot.two) S.open_two_scores++; else S.open_one_scores++;
    }
    Shot.on = 0;
}

static void play(unsigned seed)
{
    static GameState g;
    GaaMatchSettings settings;
    GameEvent last = GAME_EVENT_NONE;
    float clock = 0.0f, last_time = 0.0f;
    long t;
    memset(&S, 0, sizeof S);
    gaa_match_settings_default(&settings);
    game_apply_canonical_action_timing();
    game_init(&g);
    game_set_teams(&g, 0, 1, 9);
    g.enforce_three_v_three = g.ai_support = g.tactical_ai = 1;
    game_set_tactical_shape(&g, 0, GAME_TACTIC_TRADITIONAL);
    game_set_tactical_shape(&g, 1, GAME_TACTIC_HIGH_PRESS);
    g.use_role_profiles = g.keeper_sweeper = g.shoulder_barge = 1;
    g.advantage_enabled = g.throw_in_enforce = g.extra_time_enabled = g.auto_subs_enabled = 1;
    game_apply_match_settings(&g, &settings);
    g.sin_bin_seconds = gaa_sin_bin_real_seconds(gaa_profile_gaelic());
    g.dissent_chance = 0.05f;
    g.on_release = on_release;
    game_start_half(&g, 1);
    g.rng = seed;
    memset(&P, 0, sizeof P);
    memset(&Shot, 0, sizeof Shot);
    kickout_team = -1;
    S.matches++;
    for (t = 0; t < 60L * 60L * 25L; t++) {
        int busy = 0, was = 0;
        if (g.restart_pending) restart_kind = g.restart_type;
        if (g.ball_team >= 0 && g.ball_player >= 0) was = g.players[g.ball_team][g.ball_player].action;
        game_update_two(&g, NULL, NULL, TICK);
        if (g.ball_team >= 0 && g.ball_player >= 0) {
            busy = g.players[g.ball_team][g.ball_player].action;
            if ((busy == GAME_ACT_KICK || busy == GAME_ACT_HANDPASS) && busy != was)
                shooting = g.players[g.ball_team][g.ball_player].ai_intent == GAME_AI_SHOOT;
        }
        clock += TICK;
        if (g.event != GAME_EVENT_NONE && (g.event != last || g.event_time > last_time + 0.05f)) {
            if (g.event == GAME_EVENT_POINT || g.event == GAME_EVENT_GOAL || g.event == GAME_EVENT_TWO_POINT) scored(&g);
            else if (g.event == GAME_EVENT_FREE || g.event == GAME_EVENT_FOUL_TACKLE || g.event == GAME_EVENT_TACKLE_BEHIND ||
                     g.event == GAME_EVENT_TACKLE_SHOULDER || g.event == GAME_EVENT_ADVANTAGE_CALLBACK || g.event == GAME_EVENT_PENALTY || g.event == GAME_EVENT_PUSHED ||
                     g.event == GAME_EVENT_OVERHELD || g.event == GAME_EVENT_GROUND_HAND || g.event == GAME_EVENT_FOUR_STEPS) S.frees++;
        }
        if (g.event == GAME_EVENT_PALMED && last != GAME_EVENT_PALMED) {         /* a shot, though he never had it */
            memset(&Shot, 0, sizeof Shot);
            Shot.on = 1; Shot.team = g.last_release_team; Shot.goal_try = 1;
            Shot.origin = P.on ? P.origin : FROM_TURNOVER; Shot.zone = P.on ? P.zone : 1;
            S.shots++; S.goal_tries++; S.open_one++;
            close_possession(1);
        }
        last = g.event;
        last_time = g.event_time;
        dead |= g.restart_pending;
        if (Shot.on && (Shot.age += TICK) > 6.0f) Shot.on = 0;
        if (!g.restart_pending) S.third[part(0, g.ball.x)] += TICK;
        if (g.ball_team >= 0 && !(g.restart_pending && g.restart_type == GAME_RESTART_KICKOUT)) {
            if (P.on && P.team != g.ball_team) close_possession(0);
            last_pass = -1;
            dead = 0;
            if (!P.on) {
                float down = kickout_team >= 0 ? (kickout_team == 0 ? g.ball.x : GAME_PITCH_LENGTH - g.ball.x) : 0.0f;
                int length = down < 50.0f ? SHORT : down < 65.0f ? MEDIUM : LONG;
                memset(&P, 0, sizeof P);
                P.on = 1; P.team = g.ball_team; P.zone = part(P.team, g.ball.x);
                P.origin = kickout_team < 0 ? g.restart_type == GAME_RESTART_THROW_IN || t < 600 ? FROM_THROW_IN : FROM_TURNOVER
                         : kickout_team == P.team ? FROM_OWN_KICKOUT : FROM_THEIR_KICKOUT;
                if (kickout_team >= 0) {
                    S.by_length[length]++;
                    S.kept_length[length] += kickout_team == P.team;
                    S.kept += kickout_team == P.team;
                }
                kickout_team = -1;
            }
        }
        if (P.on && !g.restart_pending) { P.seconds += TICK; S.held += TICK; P.arc |= g.arc_time > 1.5f; }
        if (clock >= gaa_period_seconds(gaa_profile_gaelic(), g.half) && !game_play_to_finish(&g)) {
            P.on = 0;       /* cut off by the whistle for the half: nobody lost it */
            clock = 0.0f;
            if (g.half == 1) game_start_half(&g, 2);
            else break;
        }
    }
}

static double pc(double a, double b) { return b > 0 ? 100.0 * a / b : 0.0; }
#define ROW(what, ours, real) printf("  %-52s %8.1f   %s\n", what, (double)(ours), real)

int main(int argc, char **argv)
{
    static const char *origin[ORIGINS] = { "a turnover", "their own kick-out", "the other side's kick-out", "a throw-in" };
    static const char *zone[3] = { "own 45", "middle", "other side's 45" };
    static const char *real_zone[3] = { "52 / 26", "64 / 34", "77 / 49" };
    int seeds = 60, i;
    const char *json_path = NULL, *commit = NULL;
    double n = 0, m;
    MatchStats total = { 0 }, *rows;
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--seeds") && i + 1 < argc) seeds = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--json") && i + 1 < argc) json_path = argv[++i];
        else if (!strcmp(argv[i], "--commit") && i + 1 < argc) commit = argv[++i];
        else { fprintf(stderr, "usage: match_stats [--seeds N] [--json PATH --commit SHA]\n"); return 2; }
    }
    if (seeds < 1 || seeds > 10000 || (json_path && !valid_commit(commit))) {
        fprintf(stderr, "match_stats: invalid seed count or missing/invalid --commit for JSON report\n");
        return 2;
    }
    rows = (MatchStats *)calloc((size_t)seeds, sizeof *rows);
    if (!rows) { fprintf(stderr, "match_stats: unable to allocate per-match results\n"); return 2; }
    for (i = 0; i < seeds; i++) {
        play(((unsigned)i + 1u) * 2654435761u);
        rows[i] = S;
        add_stats(&total, &S);
    }
    S = total;
    for (i = 0; i < ORIGINS; i++) n += S.from[i].n;
    m = S.matches;
    if (json_path) {
        FILE *out = fopen(json_path, "w");
        if (!out) { fprintf(stderr, "match_stats: cannot open JSON output %s\n", json_path); free(rows); return 2; }
        fprintf(out, "{\n  \"schema\":\"arena-sport-match-stats-v1\",\n  \"sport\":\"gaelic\",\n  \"source_commit\":\"%s\",\n  \"ruleset\":\"GAA_2026\",\n  \"configuration\":{\"mode\":\"ai-vs-ai\",\"action_timing\":\"canonical\",\"seconds_per_match\":600,\"seed_start\":2654435761,\"seed_stride\":2654435761,\"match_count\":%d},\n  \"tool\":{\"name\":\"Gaelic_Football_3d/tools/match_stats\",\"version\":\"0.1.0\",\"compiler\":\"%s\"},\n  \"matches\":[\n", commit, seeds, __VERSION__);
        for (i = 0; i < seeds; i++) {
            if (i) fputs(",\n", out);
            fputs("    ", out);
            write_match_json(out, ((unsigned)i + 1u) * 2654435761u, &rows[i]);
        }
        fprintf(out, "\n  ],\n  \"unmeasured_metrics\":[\"solo_and_bounce_event_mix\",\"mark_type_and_contest_status\",\"restart_outcomes_beyond_kickouts\",\"player_movement_distribution\",\"support_runs\",\"role_occupancy\",\"team_shape\"]\n}\n");
        if (fclose(out) != 0) { fprintf(stderr, "match_stats: failed writing JSON output %s\n", json_path); free(rows); return 2; }
    }
    free(rows);
    printf("%d matches of ten minutes%43s\n", seeds, "ours   real, 2026");
    ROW("possessions a match, both sides", n / m, "about 84 in 70 minutes");
    ROW("possessions that end in a shot, %", pc(S.shots - 0, n), "about 74");
    ROW("possessions turned over, %", pc(S.turnovers, n), "37");
    ROW("scores a match, both sides", S.scores / m, "35.7 in 70 minutes");
    puts("shooting");
    ROW("shots that score, %", pc(S.scores, S.shots), "57");
    ROW("goals, % of scores", pc(S.goals, S.scores), "8.3 (2.8 a match)");
    ROW("goal attempts, % of shots", pc(S.goal_tries, S.shots), "10.5");
    ROW("goal attempts that go in, %", pc(S.goals, S.goal_tries), "42");
    ROW("two-pointers, % of scores", pc(S.twos, S.scores), "14.9 (5.3 a match)");
    ROW("shots from outside the arc, %", pc(S.open_two + S.placed_two, S.shots), "21.7");
    ROW("two-point shots from play that score, %", pc(S.open_two_scores, S.open_two), "37");
    ROW("one-point and goal shots from play that score, %", pc(S.open_one_scores, S.open_one), "60");
    ROW("shots from placed balls, %", pc(S.placed, S.shots), "14");
    ROW("placed balls that score, %", pc(S.placed_scores, S.placed), "69");
    {
        static const char *how[4] = { "by a hand-pass, %", "by a kick-pass, %", "taken off a man, %", "a free against or out of play, %" };
        static const char *real[4] = { "19", "16", "25", "25 (the rest: shots dropped short)" };
        puts("how the ball is lost");
        for (i = 0; i < 4; i++) ROW(how[i], pc(S.lost[i], S.turnovers), real[i]);
        ROW("taken off a man, for every 100 possessions", pc(S.lost[2], n), "9");
    }
    puts("passing and frees");
    ROW("passes a possession", (S.hand + S.kick) / n, "6.2 (middle one 5)");
    ROW("hand-passes for each kick-pass", S.kick ? (double)S.hand / S.kick : 0, "4.2");
    ROW("frees for every 100 possessions", pc(S.frees, n), "29");
    puts("kick-outs");
    ROW("won by the side kicking, %", pc(S.kept, S.by_length[0] + S.by_length[1] + S.by_length[2]), "62 to 65");
    for (i = 0; i < 3; i++) {
        static const char *len[3] = { "short (to the 50), %", "medium (50 to 65), %", "long (past the 65), %" };
        static const char *real[3] = { "25", "29", "46" };
        ROW(len[i], pc(S.by_length[i], S.by_length[0] + S.by_length[1] + S.by_length[2]), real[i]);
    }
    puts("where scores come from, %");
    ROW("turnovers", pc(S.from[FROM_TURNOVER].score, S.scores), "38");
    ROW("kick-outs", pc(S.from[FROM_OWN_KICKOUT].score + S.from[FROM_THEIR_KICKOUT].score, S.scores), "60");
    puts("territory");
    ROW("possessions starting in their own 45, %", pc(S.starts[0], n), "55 (2016)");
    ROW("possessions starting between the 45s, %", pc(S.starts[1], n), "40 (2016)");
    ROW("possessions starting in the other side's 45, %", pc(S.starts[2], n), "4 (2016)");
    ROW("ball in the middle, % of live play", pc(S.third[1], S.third[0] + S.third[1] + S.third[2]), "not found");
    puts("possession by where it came from: number, seconds, passes, % shot, % score, % that went round the arc");
    for (i = 0; i < ORIGINS; i++) {
        Tally *t = &S.from[i];
        double k = t->n ? t->n : 1;
        printf("  %-28s %6ld %6.1f %5.1f %5.0f %5.0f %5.0f\n", origin[i], t->n, t->seconds / k, t->passes / k, pc(t->shot, k), pc(t->score, k), pc(S.arc[i], k));
    }
    puts("turnovers by where they were won: number, seconds, passes, % shot / % score (real, 2016)");
    for (i = 0; i < 3; i++) {
        Tally *t = &S.zone[i];
        double k = t->n ? t->n : 1;
        printf("  %-28s %6ld %6.1f %5.1f %5.0f / %.0f   (%s)\n", zone[i], t->n, t->seconds / k, t->passes / k, pc(t->shot, k), pc(t->score, k), real_zone[i]);
    }
    printf("possession length, %% under 10 s, to 20, 30, 40, 50, 60, over (real, 2016: 19 31 24 12 6 3 4)\n ");
    for (i = 0; i < 7; i++) printf(" %4.0f", pc(S.length_s[i], n));
    puts("");
    return 0;
}
