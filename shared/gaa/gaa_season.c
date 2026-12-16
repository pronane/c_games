#include "gaa_season.h"
#include "gaa_common.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned int season_rand(GaaSeasonState *s)
{
    s->rng = s->rng * 1664525u + 1013904223u;
    if (s->rng == 0u) s->rng = 1u;
    return s->rng;
}

static int season_rand_range(GaaSeasonState *s, int lo, int hi)
{
    if (hi <= lo) return lo;
    return lo + (int)(season_rand(s) % (unsigned int)(hi - lo + 1));
}

static void sim_ai_score(GaaSeasonState *s, int knockout,
                         int *hg, int *hp, int *ht,
                         int *ag, int *ap, int *at)
{
    int is_hurling = (s->sport == 0);
    *hg = season_rand_range(s, 0, is_hurling ? 3 : 2);
    *ag = season_rand_range(s, 0, is_hurling ? 3 : 2);
    *hp = season_rand_range(s, is_hurling ? 12 : 9, is_hurling ? 24 : 18);
    *ap = season_rand_range(s, is_hurling ? 12 : 9, is_hurling ? 24 : 18);
    *ht = is_hurling ? 0 : season_rand_range(s, 0, 3);
    *at = is_hurling ? 0 : season_rand_range(s, 0, 3);
    if (!is_hurling) {
        if (*hp < *ht * 2) *hp = *ht * 2;
        if (*ap < *at * 2) *ap = *at * 2;
    }
    if (knockout && (*hg * 3 + *hp) == (*ag * 3 + *ap)) {
        if ((season_rand(s) & 1u) != 0u) (*hp)++;
        else (*ap)++;
    }
}

static void credit_ai_scorers(GaaSeasonState *s, int county, int goals, int points, int twos)
{
    /* Distribute AI match scores across forwards/midfielders (#8..#15). */
    static const int slots[8] = { 13, 14, 12, 10, 11, 9, 7, 8 };
    int g_rem = goals, p_rem = points, t_rem = twos;
    for (int i = 0; i < 8; i++) {
        int pid = slots[i];
        s->scorers[county * GAA_TEAM_SIZE + pid].matches++;
    }
    int k = 0;
    while (g_rem > 0) {
        int pid = slots[k % 6];
        s->scorers[county * GAA_TEAM_SIZE + pid].goals++;
        g_rem--;
        k++;
    }
    k = 0;
    while (t_rem > 0 && p_rem >= 2) {
        int pid = slots[(k + 1) % 6];
        s->scorers[county * GAA_TEAM_SIZE + pid].two_pointers++;
        s->scorers[county * GAA_TEAM_SIZE + pid].points += 2;
        t_rem--;
        p_rem -= 2;
        k++;
    }
    k = 0;
    while (p_rem > 0) {
        int pid = slots[k % 8];
        s->scorers[county * GAA_TEAM_SIZE + pid].points++;
        p_rem--;
        k++;
    }
}

static void apply_league_result(GaaSeasonState *s, int home, int away,
                                int hg, int hp, int ht,
                                int ag, int ap, int at)
{
    if (home < 0 || home >= GAA_TEAM_COUNT || away < 0 || away >= GAA_TEAM_COUNT) return;
    int htot = gaa_total_score(hg, hp);
    int atot = gaa_total_score(ag, ap);
    GaaLeagueRow *hr = &s->league[home];
    GaaLeagueRow *ar = &s->league[away];
    hr->played++; ar->played++;
    hr->goals_for += hg; hr->points_for += hp; hr->two_pointers_for += ht;
    hr->goals_against += ag; hr->points_against += ap;
    ar->goals_for += ag; ar->points_for += ap; ar->two_pointers_for += at;
    ar->goals_against += hg; ar->points_against += hp;
    hr->score_diff += (htot - atot);
    ar->score_diff += (atot - htot);
    if (htot > atot) {
        hr->won++; hr->league_points += 2; ar->lost++;
    } else if (atot > htot) {
        ar->won++; ar->league_points += 2; hr->lost++;
    } else {
        hr->drawn++; ar->drawn++;
        hr->league_points += 1; ar->league_points += 1;
    }
}

/* 4-team double round-robin schedule (6 rounds, 2 fixtures per round). */
static void league_pairings(int round, int pair_idx, int *out_h, int *out_a)
{
    static const int sched[6][2][2] = {
        { { 0, 1 }, { 2, 3 } },
        { { 0, 2 }, { 1, 3 } },
        { { 0, 3 }, { 1, 2 } },
        { { 1, 0 }, { 3, 2 } },
        { { 2, 0 }, { 3, 1 } },
        { { 3, 0 }, { 2, 1 } }
    };
    int r = round % 6;
    *out_h = sched[r][pair_idx][0];
    *out_a = sched[r][pair_idx][1];
}

void gaa_season_reset_league(GaaSeasonState *s)
{
    if (!s) return;
    s->league_round = 0;
    s->league_champion = -1;
    memset(s->league, 0, sizeof s->league);
    for (int c = 0; c < GAA_TEAM_COUNT; c++) s->league[c].county = c;
    memset(&s->league_final, 0, sizeof s->league_final);
    s->league_final.home = -1;
    s->league_final.away = -1;
    s->league_final.winner = -1;
}

void gaa_season_reset_championship(GaaSeasonState *s)
{
    if (!s) return;
    s->champ_round = 0;
    s->champ_eliminated = 0;
    s->prov_champion = -1;
    s->champ_champion = -1;
    memset(s->champ_ties, 0, sizeof s->champ_ties);
    for (int r = 0; r < GAA_CHAMP_ROUNDS; r++) {
        for (int t = 0; t < 2; t++) {
            s->champ_ties[r][t].home = -1;
            s->champ_ties[r][t].away = -1;
            s->champ_ties[r][t].winner = -1;
        }
    }
    /* Round 0: Provincial Semi-Finals (rotate pairings deterministically via rng). */
    int shift = (int)(season_rand(s) % GAA_TEAM_COUNT);
    int order[GAA_TEAM_COUNT];
    for (int i = 0; i < GAA_TEAM_COUNT; i++) order[i] = (i + shift) % GAA_TEAM_COUNT;
    s->champ_ties[0][0].home = order[0];
    s->champ_ties[0][0].away = order[1];
    s->champ_ties[0][1].home = order[2];
    s->champ_ties[0][1].away = order[3];
}

/* ---------- fictional county creation suite (#697) ---------- */

static void sanitize_hex(char out[8], const char *in, const char *fallback)
{
    if (in && in[0] == '#' && strlen(in) == 7) {
        int ok = 1;
        for (int i = 1; i < 7; i++) {
            char c = in[i];
            if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) { ok = 0; break; }
        }
        if (ok) { memcpy(out, in, 7); out[7] = '\0'; return; }
    }
    memcpy(out, fallback, 7); out[7] = '\0';
}

GaaCustomCounty gaa_season_create_fictional_county(const char *name,
                                                   const char *primary,
                                                   const char *secondary,
                                                   const char *short_name,
                                                   float rating)
{
    GaaCustomCounty c;
    memset(&c, 0, sizeof c);
    const char *nm = (name && name[0]) ? name : "Custom County";
    size_t n = strlen(nm);
    if (n >= sizeof c.name) n = sizeof c.name - 1;
    memcpy(c.name, nm, n); c.name[n] = '\0';
    /* id: lower alnum + '_' from name */
    size_t idp = 0;
    for (size_t i = 0; i < n && idp < sizeof c.id - 1; i++) {
        char ch = nm[i];
        if (ch >= 'A' && ch <= 'Z') c.id[idp++] = (char)(ch - 'A' + 'a');
        else if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9')) c.id[idp++] = ch;
        else if (ch == ' ' || ch == '-' || ch == '\'') c.id[idp++] = '_';
    }
    if (idp == 0) { memcpy(c.id, "custom", 6); idp = 6; }
    c.id[idp] = '\0';
    const char *sn = short_name && short_name[0] ? short_name : c.name;
    /* short_name: first 3 alnum upper */
    size_t snp = 0;
    for (size_t i = 0; i < strlen(sn) && snp < sizeof c.short_name - 1; i++) {
        char ch = sn[i];
        if ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9')) {
            if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
            c.short_name[snp++] = ch;
            if (snp >= 3) break;
        }
    }
    if (snp == 0) { memcpy(c.short_name, "CUS", 3); snp = 3; }
    c.short_name[snp] = '\0';
    sanitize_hex(c.primary, primary, "#0b2545");
    sanitize_hex(c.secondary, secondary, "#ffd23f");
    if (rating < 0.55f) rating = 0.55f;
    if (rating > 0.95f) rating = 0.95f;
    c.rating = rating;
    c.custom = 1;
    return c;
}

int gaa_season_add_custom_county(GaaSeasonState *s, const GaaCustomCounty *county, int slot)
{
    if (!s || !county || !county->custom) return 0;
    if (slot < 0 || slot >= GAA_TEAM_COUNT) return 0;
    s->custom_counties[slot] = *county;
    return 1;
}

const char *gaa_season_team_name(const GaaSeasonState *s, int team_index)
{
    if (team_index < 0 || team_index >= GAA_TEAM_COUNT) return "Unknown";
    if (s && s->custom_counties[team_index].custom) return s->custom_counties[team_index].name;
    return gaa_team_name(team_index);
}

void gaa_season_init(GaaSeasonState *s, int sport, int user_county, unsigned int seed)
{
    if (!s) return;
    memset(s, 0, sizeof *s);
    s->sport = sport ? 1 : 0;
    s->user_county = ((user_county % GAA_TEAM_COUNT) + GAA_TEAM_COUNT) % GAA_TEAM_COUNT;
    s->active_mode = GAA_SEASON_CHAMPIONSHIP;
    s->rng = seed ? seed : 202607u;
    gaa_match_settings_default(&s->match_settings);
    for (int c = 0; c < GAA_TEAM_COUNT; c++) {
        for (int j = 0; j < GAA_TEAM_SIZE; j++) {
            GaaScorerStat *st = &s->scorers[c * GAA_TEAM_SIZE + j];
            st->county = c;
            st->jersey = j + 1;
        }
    }
    for (int c = 0; c < GAA_TEAM_COUNT; c++) {
        GaaCustomCounty *cc = &s->custom_counties[c];
        snprintf(cc->id, sizeof cc->id, "default_%d", c);
        snprintf(cc->name, sizeof cc->name, "%s", gaa_team_name(c));
        snprintf(cc->short_name, sizeof cc->short_name, "D%d", c);
        cc->custom = 0;
    }
    gaa_season_reset_league(s);
    gaa_season_reset_championship(s);
}

const char *gaa_season_champ_round_name(int round)
{
    switch (round) {
    case 0: return "Provincial Semi-Final";
    case 1: return "Provincial Final & Qualifier";
    case 2: return "All-Ireland Semi-Final";
    case 3: return "All-Ireland Final";
    default: return "Championship Complete";
    }
}

static int compare_league_rows(const void *pa, const void *pb)
{
    const GaaLeagueRow *a = (const GaaLeagueRow *)pa;
    const GaaLeagueRow *b = (const GaaLeagueRow *)pb;
    if (b->league_points != a->league_points) return b->league_points - a->league_points;
    if (b->score_diff != a->score_diff) return b->score_diff - a->score_diff;
    int atot = gaa_total_score(a->goals_for, a->points_for);
    int btot = gaa_total_score(b->goals_for, b->points_for);
    if (btot != atot) return btot - atot;
    return a->county - b->county;
}

void gaa_season_league_table(const GaaSeasonState *s, GaaLeagueRow out_rows[GAA_TEAM_COUNT])
{
    if (!s || !out_rows) return;
    memcpy(out_rows, s->league, sizeof s->league);
    qsort(out_rows, GAA_TEAM_COUNT, sizeof(GaaLeagueRow), compare_league_rows);
}

static void setup_league_final_if_needed(GaaSeasonState *s)
{
    if (s->league_round == GAA_SEASON_LEAGUE_ROUNDS && s->league_final.home < 0) {
        GaaLeagueRow rows[GAA_TEAM_COUNT];
        gaa_season_league_table(s, rows);
        s->league_final.home = rows[0].county;
        s->league_final.away = rows[1].county;
        s->league_final.winner = -1;
        s->league_final.played = 0;
    }
}

static void advance_champ_round(GaaSeasonState *s)
{
    int r = s->champ_round;
    if (r == 0) {
        int w0 = s->champ_ties[0][0].winner;
        int w1 = s->champ_ties[0][1].winner;
        int l0 = (w0 == s->champ_ties[0][0].home) ? s->champ_ties[0][0].away : s->champ_ties[0][0].home;
        int l1 = (w1 == s->champ_ties[0][1].home) ? s->champ_ties[0][1].away : s->champ_ties[0][1].home;
        /* Tie 0: Provincial Final; Tie 1: All-Ireland Qualifier. */
        s->champ_ties[1][0].home = w0; s->champ_ties[1][0].away = w1;
        s->champ_ties[1][1].home = l0; s->champ_ties[1][1].away = l1;
        s->champ_round = 1;
    } else if (r == 1) {
        int pf_win = s->champ_ties[1][0].winner;
        int pf_los = (pf_win == s->champ_ties[1][0].home) ? s->champ_ties[1][0].away : s->champ_ties[1][0].home;
        int q_win  = s->champ_ties[1][1].winner;
        int q_los  = (q_win == s->champ_ties[1][1].home) ? s->champ_ties[1][1].away : s->champ_ties[1][1].home;
        s->prov_champion = pf_win;
        if (pf_win == s->user_county) s->provincial_titles++;
        if (s->user_county == q_los) s->champ_eliminated = 1;
        /* Semi-Finals: Provincial Champ vs Qualifier Winner; Provincial Runner-up vs 4th place playoff or direct bracket */
        s->champ_ties[2][0].home = pf_win; s->champ_ties[2][0].away = q_win;
        s->champ_ties[2][1].home = pf_los; s->champ_ties[2][1].away = q_los;
        s->champ_round = 2;
    } else if (r == 2) {
        int s0_win = s->champ_ties[2][0].winner;
        int s1_win = s->champ_ties[2][1].winner;
        if (s->user_county != s0_win && s->user_county != s1_win) s->champ_eliminated = 1;
        s->champ_ties[3][0].home = s0_win;
        s->champ_ties[3][0].away = s1_win;
        s->champ_ties[3][1].home = -1;
        s->champ_ties[3][1].away = -1;
        s->champ_round = 3;
    } else if (r == 3) {
        int champ = s->champ_ties[3][0].winner;
        s->champ_champion = champ;
        if (champ == s->user_county) s->all_ireland_titles++;
        if (s->user_county != champ) s->champ_eliminated = 1;
        s->champ_round = 4;
    }
}

int gaa_season_next_fixture(const GaaSeasonState *s, int *out_home, int *out_away,
                            char *out_label, size_t label_cap)
{
    if (!s) return 0;
    if (s->active_mode == GAA_SEASON_LEAGUE) {
        if (s->league_round < GAA_SEASON_LEAGUE_ROUNDS) {
            for (int p = 0; p < 2; p++) {
                int h, a;
                league_pairings(s->league_round, p, &h, &a);
                if (h == s->user_county || a == s->user_county) {
                    if (out_home) *out_home = h;
                    if (out_away) *out_away = a;
                    if (out_label && label_cap > 0)
                        snprintf(out_label, label_cap, "League Rd %d/%d", s->league_round + 1, GAA_SEASON_LEAGUE_ROUNDS);
                    return 1;
                }
            }
        } else if (s->league_round == GAA_SEASON_LEAGUE_ROUNDS &&
                   (s->league_final.home == s->user_county || s->league_final.away == s->user_county) &&
                   !s->league_final.played) {
            if (out_home) *out_home = s->league_final.home;
            if (out_away) *out_away = s->league_final.away;
            if (out_label && label_cap > 0) snprintf(out_label, label_cap, "National League Final");
            return 1;
        }
        if (out_label && label_cap > 0) snprintf(out_label, label_cap, "League Complete");
        return 0;
    } else {
        int r = s->champ_round;
        if (r >= GAA_CHAMP_ROUNDS || s->champ_eliminated) {
            if (out_label && label_cap > 0) snprintf(out_label, label_cap, "%s", gaa_season_champ_round_name(r));
            return 0;
        }
        int nties = (r == 3) ? 1 : 2;
        for (int t = 0; t < nties; t++) {
            const GaaBracketTie *tie = &s->champ_ties[r][t];
            if (!tie->played && (tie->home == s->user_county || tie->away == s->user_county)) {
                if (out_home) *out_home = tie->home;
                if (out_away) *out_away = tie->away;
                if (out_label && label_cap > 0) {
                    if (r == 1) snprintf(out_label, label_cap, "%s", t == 0 ? "Provincial Final" : "All-Ireland Qualifier");
                    else snprintf(out_label, label_cap, "%s", gaa_season_champ_round_name(r));
                }
                return 1;
            }
        }
        if (out_label && label_cap > 0) snprintf(out_label, label_cap, "%s", gaa_season_champ_round_name(r));
        return 0;
    }
}

void gaa_season_record_match(
    GaaSeasonState *s,
    int home, int away,
    int home_goals, int home_points, int home_twos,
    int away_goals, int away_points, int away_twos,
    const int player_goals[2][GAA_TEAM_SIZE],
    const int player_points[2][GAA_TEAM_SIZE],
    const int player_twos[2][GAA_TEAM_SIZE])
{
    if (!s || home < 0 || home >= GAA_TEAM_COUNT || away < 0 || away >= GAA_TEAM_COUNT) return;
    int htot = gaa_total_score(home_goals, home_points);
    int atot = gaa_total_score(away_goals, away_points);

    s->matches_played++;
    if (home == s->user_county || away == s->user_county) {
        int user_side = (home == s->user_county) ? 0 : 1;
        int utot = user_side == 0 ? htot : atot;
        int otot = user_side == 0 ? atot : htot;
        if (utot > otot) s->wins++;
        else if (utot < otot) s->losses++;
        else s->draws++;
        s->total_goals += (user_side == 0) ? home_goals : away_goals;
        s->total_points += (user_side == 0) ? home_points : away_points;
        s->total_two_pointers += (user_side == 0) ? home_twos : away_twos;
    }

    for (int side = 0; side < 2; side++) {
        int county = (side == 0) ? home : away;
        for (int j = 0; j < GAA_TEAM_SIZE; j++) {
            GaaScorerStat *st = &s->scorers[county * GAA_TEAM_SIZE + j];
            st->matches++;
            if (player_goals) st->goals += player_goals[side][j];
            if (player_points) st->points += player_points[side][j];
            if (player_twos) st->two_pointers += player_twos[side][j];
        }
    }

    if (s->active_mode == GAA_SEASON_LEAGUE) {
        if (s->league_round < GAA_SEASON_LEAGUE_ROUNDS) {
            apply_league_result(s, home, away, home_goals, home_points, home_twos,
                                away_goals, away_points, away_twos);
            /* Simulate the parallel fixture in this round. */
            for (int p = 0; p < 2; p++) {
                int oh, oa;
                league_pairings(s->league_round, p, &oh, &oa);
                if (oh != home && oa != away && oh != away && oa != home) {
                    int hg, hp, ht, ag, ap, at;
                    sim_ai_score(s, 0, &hg, &hp, &ht, &ag, &ap, &at);
                    apply_league_result(s, oh, oa, hg, hp, ht, ag, ap, at);
                    credit_ai_scorers(s, oh, hg, hp, ht);
                    credit_ai_scorers(s, oa, ag, ap, at);
                }
            }
            s->league_round++;
            setup_league_final_if_needed(s);
        } else if (s->league_round == GAA_SEASON_LEAGUE_ROUNDS && !s->league_final.played) {
            s->league_final.home_goals = home_goals;
            s->league_final.home_points = home_points;
            s->league_final.away_goals = away_goals;
            s->league_final.away_points = away_points;
            s->league_final.played = 1;
            s->league_final.winner = (htot >= atot) ? home : away;
            s->league_champion = s->league_final.winner;
            if (s->league_champion == s->user_county) s->league_titles++;
            s->league_round = GAA_SEASON_LEAGUE_ROUNDS + 1;
        }
    } else {
        int r = s->champ_round;
        if (r < GAA_CHAMP_ROUNDS) {
            int nties = (r == 3) ? 1 : 2;
            for (int t = 0; t < nties; t++) {
                GaaBracketTie *tie = &s->champ_ties[r][t];
                if (tie->played) continue;
                if ((tie->home == home && tie->away == away) ||
                    (tie->home == away && tie->away == home)) {
                    int swapped = (tie->home == away);
                    tie->home_goals = swapped ? away_goals : home_goals;
                    tie->home_points = swapped ? away_points : home_points;
                    tie->away_goals = swapped ? home_goals : away_goals;
                    tie->away_points = swapped ? home_points : away_points;
                    tie->played = 1;
                    int th = gaa_total_score(tie->home_goals, tie->home_points);
                    int ta = gaa_total_score(tie->away_goals, tie->away_points);
                    tie->winner = (th >= ta) ? tie->home : tie->away;
                } else if (tie->home >= 0 && tie->away >= 0) {
                    int hg, hp, ht, ag, ap, at;
                    sim_ai_score(s, 1, &hg, &hp, &ht, &ag, &ap, &at);
                    tie->home_goals = hg; tie->home_points = hp;
                    tie->away_goals = ag; tie->away_points = ap;
                    tie->played = 1;
                    tie->winner = (gaa_total_score(hg, hp) >= gaa_total_score(ag, ap)) ? tie->home : tie->away;
                    credit_ai_scorers(s, tie->home, hg, hp, ht);
                    credit_ai_scorers(s, tie->away, ag, ap, at);
                }
            }
            advance_champ_round(s);
        }
    }
}

int gaa_season_sim_round(GaaSeasonState *s)
{
    if (!s) return 0;
    if (s->active_mode == GAA_SEASON_LEAGUE) {
        if (s->league_round < GAA_SEASON_LEAGUE_ROUNDS) {
            for (int p = 0; p < 2; p++) {
                int oh, oa, hg, hp, ht, ag, ap, at;
                league_pairings(s->league_round, p, &oh, &oa);
                sim_ai_score(s, 0, &hg, &hp, &ht, &ag, &ap, &at);
                apply_league_result(s, oh, oa, hg, hp, ht, ag, ap, at);
                credit_ai_scorers(s, oh, hg, hp, ht);
                credit_ai_scorers(s, oa, ag, ap, at);
            }
            s->league_round++;
            setup_league_final_if_needed(s);
            return 1;
        } else if (s->league_round == GAA_SEASON_LEAGUE_ROUNDS && !s->league_final.played) {
            int hg, hp, ht, ag, ap, at;
            sim_ai_score(s, 1, &hg, &hp, &ht, &ag, &ap, &at);
            s->league_final.home_goals = hg; s->league_final.home_points = hp;
            s->league_final.away_goals = ag; s->league_final.away_points = ap;
            s->league_final.played = 1;
            s->league_final.winner = (gaa_total_score(hg, hp) >= gaa_total_score(ag, ap))
                                         ? s->league_final.home : s->league_final.away;
            s->league_champion = s->league_final.winner;
            if (s->league_champion == s->user_county) s->league_titles++;
            credit_ai_scorers(s, s->league_final.home, hg, hp, ht);
            credit_ai_scorers(s, s->league_final.away, ag, ap, at);
            s->league_round = GAA_SEASON_LEAGUE_ROUNDS + 1;
            return 1;
        }
        return 0;
    } else {
        int r = s->champ_round;
        if (r >= GAA_CHAMP_ROUNDS) return 0;
        int nties = (r == 3) ? 1 : 2;
        for (int t = 0; t < nties; t++) {
            GaaBracketTie *tie = &s->champ_ties[r][t];
            if (!tie->played && tie->home >= 0 && tie->away >= 0) {
                int hg, hp, ht, ag, ap, at;
                sim_ai_score(s, 1, &hg, &hp, &ht, &ag, &ap, &at);
                tie->home_goals = hg; tie->home_points = hp;
                tie->away_goals = ag; tie->away_points = ap;
                tie->played = 1;
                tie->winner = (gaa_total_score(hg, hp) >= gaa_total_score(ag, ap)) ? tie->home : tie->away;
                credit_ai_scorers(s, tie->home, hg, hp, ht);
                credit_ai_scorers(s, tie->away, ag, ap, at);
            }
        }
        advance_champ_round(s);
        return 1;
    }
}

static int compare_scorers(const void *pa, const void *pb)
{
    const GaaScorerStat *a = (const GaaScorerStat *)pa;
    const GaaScorerStat *b = (const GaaScorerStat *)pb;
    int atot = gaa_total_score(a->goals, a->points);
    int btot = gaa_total_score(b->goals, b->points);
    if (btot != atot) return btot - atot;
    if (b->goals != a->goals) return b->goals - a->goals;
    if (b->two_pointers != a->two_pointers) return b->two_pointers - a->two_pointers;
    if (a->county != b->county) return a->county - b->county;
    return a->jersey - b->jersey;
}

int gaa_season_top_scorers(const GaaSeasonState *s, GaaScorerStat *out_list, int max_count)
{
    GaaScorerStat tmp[GAA_SEASON_SCORERS];
    int count = 0;
    if (!s || !out_list || max_count <= 0) return 0;
    for (int i = 0; i < GAA_SEASON_SCORERS; i++) {
        if (s->scorers[i].goals > 0 || s->scorers[i].points > 0) {
            tmp[count++] = s->scorers[i];
        }
    }
    qsort(tmp, (size_t)count, sizeof(GaaScorerStat), compare_scorers);
    if (count > max_count) count = max_count;
    memcpy(out_list, tmp, (size_t)count * sizeof(GaaScorerStat));
    return count;
}

int gaa_season_save_text(const GaaSeasonState *s, char *buf, size_t cap)
{
    size_t pos = 0;
    if (!s || !buf || cap == 0) return 0;
    #define EMIT(...) do { \
        int n = snprintf(buf + pos, cap - pos, __VA_ARGS__); \
        if (n < 0 || pos + (size_t)n >= cap) return 0; \
        pos += (size_t)n; \
    } while (0)

    EMIT("gaa_season_v1=1\n");
    EMIT("sport=%d\nuser_county=%d\nactive_mode=%d\nrng=%u\n",
         s->sport, s->user_county, (int)s->active_mode, s->rng);
    EMIT("match_settings=%d,%u,%d,%d,%d,%d,%d,%d,%d\n",
         s->match_settings.version, s->match_settings.seed,
         (int)s->match_settings.difficulty, (int)s->match_settings.assists,
         s->match_settings.match_minutes, s->match_settings.wind,
         s->match_settings.referee_strictness, s->match_settings.camera_preset,
         s->match_settings.hook_block_assist);
    EMIT("league_round=%d\nleague_champion=%d\n", s->league_round, s->league_champion);
    EMIT("champ_round=%d\nchamp_eliminated=%d\nprov_champion=%d\nchamp_champion=%d\n",
         s->champ_round, s->champ_eliminated, s->prov_champion, s->champ_champion);
    EMIT("career=%d,%d,%d,%d,%d,%d,%d,%d,%d,%d\n",
         s->matches_played, s->wins, s->draws, s->losses,
         s->total_goals, s->total_points, s->total_two_pointers,
         s->league_titles, s->provincial_titles, s->all_ireland_titles);
    for (int c = 0; c < GAA_TEAM_COUNT; c++) {
        const GaaLeagueRow *r = &s->league[c];
        EMIT("league_%d=%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d\n", c,
             r->county, r->played, r->won, r->drawn, r->lost,
             r->goals_for, r->points_for, r->two_pointers_for,
             r->goals_against, r->points_against, r->score_diff, r->league_points);
    }
    EMIT("league_final=%d,%d,%d,%d,%d,%d,%d,%d\n",
         s->league_final.home, s->league_final.away,
         s->league_final.home_goals, s->league_final.home_points,
         s->league_final.away_goals, s->league_final.away_points,
         s->league_final.winner, s->league_final.played);
    for (int r = 0; r < GAA_CHAMP_ROUNDS; r++) {
        for (int t = 0; t < 2; t++) {
            const GaaBracketTie *tie = &s->champ_ties[r][t];
            EMIT("champ_%d_%d=%d,%d,%d,%d,%d,%d,%d,%d\n", r, t,
                 tie->home, tie->away, tie->home_goals, tie->home_points,
                 tie->away_goals, tie->away_points, tie->winner, tie->played);
        }
    }
    for (int c = 0; c < GAA_TEAM_COUNT; c++) {
        const GaaCustomCounty *cc = &s->custom_counties[c];
        if (!cc->custom) continue;
        EMIT("custom_%d=%s|%s|%s|%s|%s|%.3f|%d\n", c,
             cc->id, cc->name, cc->short_name, cc->primary, cc->secondary, cc->rating, cc->custom);
    }
    for (int i = 0; i < GAA_SEASON_SCORERS; i++) {
        const GaaScorerStat *st = &s->scorers[i];
        if (st->goals == 0 && st->points == 0 && st->two_pointers == 0 && st->matches == 0) continue;
        EMIT("scorer_%d=%d,%d,%d,%d,%d,%d\n", i,
             st->county, st->jersey, st->goals, st->points, st->two_pointers, st->matches);
    }
    #undef EMIT
    return 1;
}

int gaa_season_load_text(GaaSeasonState *s, const char *text)
{
    if (!s || !text || !strstr(text, "gaa_season_v1=1")) return 0;
    GaaSeasonState tmp;
    gaa_season_init(&tmp, 0, 0, 1u);
    const char *p = text;
    char line[256];
    while (*p) {
        size_t len = 0;
        while (p[len] && p[len] != '\n' && p[len] != '\r' && len < sizeof line - 1) len++;
        memcpy(line, p, len);
        line[len] = '\0';
        p += len;
        while (*p == '\n' || *p == '\r') p++;

        int a, b, c, d, e, f, g, h, i, j, k, l;
        unsigned int u;
        if (sscanf(line, "sport=%d", &a) == 1) tmp.sport = a ? 1 : 0;
        else if (sscanf(line, "user_county=%d", &a) == 1) tmp.user_county = ((a % GAA_TEAM_COUNT) + GAA_TEAM_COUNT) % GAA_TEAM_COUNT;
        else if (sscanf(line, "active_mode=%d", &a) == 1) tmp.active_mode = a ? GAA_SEASON_CHAMPIONSHIP : GAA_SEASON_LEAGUE;
        else if (sscanf(line, "rng=%u", &u) == 1) tmp.rng = u ? u : 1u;
        else if (sscanf(line, "match_settings=%d,%u,%d,%d,%d,%d,%d,%d,%d",
                        &a, &u, &b, &c, &d, &e, &f, &g, &h) == 9) {
            tmp.match_settings.version = a;
            tmp.match_settings.seed = u;
            if (b >= 0 && b < GAA_DIFFICULTY_COUNT) tmp.match_settings.difficulty = (GaaDifficulty)b;
            if (c >= 0 && c < GAA_ASSISTS_COUNT) tmp.match_settings.assists = (GaaAssistProfile)c;
            tmp.match_settings.match_minutes = d;
            tmp.match_settings.wind = e ? 1 : 0;
            tmp.match_settings.referee_strictness = f;
            tmp.match_settings.camera_preset = g;
            tmp.match_settings.hook_block_assist = h ? 1 : 0;
        }
        else if (sscanf(line, "league_round=%d", &a) == 1) tmp.league_round = a;
        else if (sscanf(line, "league_champion=%d", &a) == 1) tmp.league_champion = a;
        else if (sscanf(line, "champ_round=%d", &a) == 1) tmp.champ_round = a;
        else if (sscanf(line, "champ_eliminated=%d", &a) == 1) tmp.champ_eliminated = a;
        else if (sscanf(line, "prov_champion=%d", &a) == 1) tmp.prov_champion = a;
        else if (sscanf(line, "champ_champion=%d", &a) == 1) tmp.champ_champion = a;
        else if (sscanf(line, "career=%d,%d,%d,%d,%d,%d,%d,%d,%d,%d",
                        &a, &b, &c, &d, &e, &f, &g, &h, &i, &j) == 10) {
            tmp.matches_played = a; tmp.wins = b; tmp.draws = c; tmp.losses = d;
            tmp.total_goals = e; tmp.total_points = f; tmp.total_two_pointers = g;
            tmp.league_titles = h; tmp.provincial_titles = i; tmp.all_ireland_titles = j;
        } else if (sscanf(line, "league_final=%d,%d,%d,%d,%d,%d,%d,%d",
                          &a, &b, &c, &d, &e, &f, &g, &h) == 8) {
            tmp.league_final.home = a; tmp.league_final.away = b;
            tmp.league_final.home_goals = c; tmp.league_final.home_points = d;
            tmp.league_final.away_goals = e; tmp.league_final.away_points = f;
            tmp.league_final.winner = g; tmp.league_final.played = h;
        } else if (strncmp(line, "league_", 7) == 0 && line[7] >= '0' && line[7] <= '3') {
            int idx = line[7] - '0';
            if (sscanf(line + 9, "%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d",
                       &a, &b, &c, &d, &e, &f, &g, &h, &i, &j, &k, &l) == 12) {
                GaaLeagueRow *r = &tmp.league[idx];
                r->county = a; r->played = b; r->won = c; r->drawn = d; r->lost = e;
                r->goals_for = f; r->points_for = g; r->two_pointers_for = h;
                r->goals_against = i; r->points_against = j; r->score_diff = k; r->league_points = l;
            }
        } else if (strncmp(line, "champ_", 6) == 0) {
            int r, t;
            if (sscanf(line, "champ_%d_%d=%d,%d,%d,%d,%d,%d,%d,%d",
                       &r, &t, &a, &b, &c, &d, &e, &f, &g, &h) == 10 &&
                r >= 0 && r < GAA_CHAMP_ROUNDS && t >= 0 && t < 2) {
                GaaBracketTie *tie = &tmp.champ_ties[r][t];
                tie->home = a; tie->away = b;
                tie->home_goals = c; tie->home_points = d;
                tie->away_goals = e; tie->away_points = f;
                tie->winner = g; tie->played = h;
            }
        } else if (strncmp(line, "custom_", 7) == 0 && line[7] >= '0' && line[7] <= '3') {
            int idx = line[7] - '0';
            char id[16] = {0}, name[32] = {0}, sn[8] = {0}, pri[8] = {0}, sec[8] = {0};
            float rt = 0.75f; int cust = 1;
            /* format: custom_N=id|name|short|primary|secondary|rating|custom */
            if (sscanf(line, "custom_%d=%15[^|]|%31[^|]|%7[^|]|%7[^|]|%7[^|]|%f|%d",
                       &idx, id, name, sn, pri, sec, &rt, &cust) >= 7 &&
                idx >= 0 && idx < GAA_TEAM_COUNT) {
                GaaCustomCounty *cc = &tmp.custom_counties[idx];
                snprintf(cc->id, sizeof cc->id, "%s", id);
                snprintf(cc->name, sizeof cc->name, "%s", name);
                snprintf(cc->short_name, sizeof cc->short_name, "%s", sn);
                sanitize_hex(cc->primary, pri, "#0b2545");
                sanitize_hex(cc->secondary, sec, "#ffd23f");
                if (rt < 0.55f) rt = 0.55f;
                if (rt > 0.95f) rt = 0.95f;
                cc->rating = rt; cc->custom = cust ? 1 : 0;
            }
        } else if (strncmp(line, "scorer_", 7) == 0) {
            int idx;
            if (sscanf(line, "scorer_%d=%d,%d,%d,%d,%d,%d",
                       &idx, &a, &b, &c, &d, &e, &f) == 7 &&
                idx >= 0 && idx < GAA_SEASON_SCORERS) {
                GaaScorerStat *st = &tmp.scorers[idx];
                st->county = a; st->jersey = b;
                st->goals = c; st->points = d; st->two_pointers = e; st->matches = f;
            }
        }
    }
    *s = tmp;
    return 1;
}

int gaa_season_save_file(const GaaSeasonState *s, const char *path)
{
    char buf[16384];
    FILE *fp;
    if (!s || !path) return 0;
    if (!gaa_season_save_text(s, buf, sizeof buf)) return 0;
    fp = fopen(path, "wb");
    if (!fp) return 0;
    size_t len = strlen(buf);
    int ok = (fwrite(buf, 1, len, fp) == len);
    fclose(fp);
    return ok;
}

int gaa_season_load_file(GaaSeasonState *s, const char *path)
{
    char buf[16384];
    FILE *fp;
    size_t n;
    if (!s || !path) return 0;
    fp = fopen(path, "rb");
    if (!fp) return 0;
    n = fread(buf, 1, sizeof buf - 1, fp);
    fclose(fp);
    buf[n] = '\0';
    return gaa_season_load_text(s, buf);
}
