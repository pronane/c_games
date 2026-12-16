#ifndef SHARED_GAA_SEASON_H
#define SHARED_GAA_SEASON_H

#include "gaa_rules.h"
#include "gaa_match_settings.h"
#include <stddef.h>

/*
 * Shared National League & Provincial/All-Ireland Championship state,
 * persistent top-scorer tables, 2-pointer tallies, and save/load support
 * for Hurling 3D (#598) and Gaelic Football 3D (#603).
 * Pure C99 — zero raylib or rendering dependencies.
 */

#define GAA_SEASON_LEAGUE_ROUNDS 6   /* double round-robin among 4 counties + League Final */
#define GAA_CHAMP_ROUNDS 4           /* 0: Prov Semi, 1: Prov Final/Qual, 2: All-Ireland Semi, 3: Final */
#define GAA_SEASON_SCORERS (GAA_TEAM_COUNT * GAA_TEAM_SIZE)

typedef enum GaaSeasonMode {
    GAA_SEASON_LEAGUE = 0,
    GAA_SEASON_CHAMPIONSHIP = 1
} GaaSeasonMode;

typedef struct GaaLeagueRow {
    int county;
    int played;
    int won;
    int drawn;
    int lost;
    int goals_for;
    int points_for;
    int two_pointers_for;
    int goals_against;
    int points_against;
    int score_diff;
    int league_points;
} GaaLeagueRow;

typedef struct GaaBracketTie {
    int home;
    int away;
    int home_goals;
    int home_points;
    int away_goals;
    int away_points;
    int winner;     /* -1 = unplayed */
    int played;
} GaaBracketTie;

typedef struct GaaScorerStat {
    int county;
    int jersey;     /* 1..15 */
    int goals;
    int points;
    int two_pointers;
    int matches;
} GaaScorerStat;

/* Fictional county — Gaelic creation suite (#697, mirrors Aussie FictionalClub). */
typedef struct GaaCustomCounty {
    char id[16];
    char name[32];
    char short_name[8];
    char primary[8];   /* #RRGGBB */
    char secondary[8];
    float rating;      /* 0.55..0.95 */
    int custom;        /* 0 = default county, 1 = user-created */
} GaaCustomCounty;

typedef struct GaaSeasonState {
    int sport;              /* 0 = Hurling, 1 = Gaelic Football */
    int user_county;        /* 0..GAA_TEAM_COUNT-1 */
    GaaSeasonMode active_mode;
    unsigned int rng;

    /* Division 1 National League */
    int league_round;       /* 0..GAA_SEASON_LEAGUE_ROUNDS (6 = Final pending, 7 = Complete) */
    int league_champion;    /* -1 until final complete */
    GaaLeagueRow league[GAA_TEAM_COUNT];
    GaaBracketTie league_final;

    /* Provincial + All-Ireland Championship */
    int champ_round;        /* 0..GAA_CHAMP_ROUNDS (4 = Complete) */
    int champ_eliminated;
    int prov_champion;      /* -1 until Round 1 decided */
    int champ_champion;     /* -1 until All-Ireland Final decided */
    GaaBracketTie champ_ties[GAA_CHAMP_ROUNDS][2];

    /* Persistent career & match stats */
    int matches_played;
    int wins;
    int draws;
    int losses;
    int total_goals;
    int total_points;
    int total_two_pointers;
    int league_titles;
    int provincial_titles;
    int all_ireland_titles;

    GaaScorerStat scorers[GAA_SEASON_SCORERS];
    GaaCustomCounty custom_counties[GAA_TEAM_COUNT]; /* #697: creation suite overrides */
    GaaMatchSettings match_settings;   /* #825: saved with the season, defaults on old saves */
} GaaSeasonState;

void gaa_season_init(GaaSeasonState *s, int sport, int user_county, unsigned int seed);
void gaa_season_reset_league(GaaSeasonState *s);
void gaa_season_reset_championship(GaaSeasonState *s);

/* Returns 1 if the user has a pending fixture in the active competition, 0 otherwise. */
int gaa_season_next_fixture(const GaaSeasonState *s, int *out_home, int *out_away,
                            char *out_label, size_t label_cap);

/* Record a played match result & advance the active competition (simulating AI ties). */
void gaa_season_record_match(
    GaaSeasonState *s,
    int home, int away,
    int home_goals, int home_points, int home_twos,
    int away_goals, int away_points, int away_twos,
    const int player_goals[2][GAA_TEAM_SIZE],
    const int player_points[2][GAA_TEAM_SIZE],
    const int player_twos[2][GAA_TEAM_SIZE]);

/* Simulate one AI-only round or step when the user is resting/eliminated. */
int gaa_season_sim_round(GaaSeasonState *s);

/* Sorted league standings (top to bottom). */
void gaa_season_league_table(const GaaSeasonState *s, GaaLeagueRow out_rows[GAA_TEAM_COUNT]);

/* Top N scorers sorted descending by total score (goals*3 + points). Returns count written. */
int gaa_season_top_scorers(const GaaSeasonState *s, GaaScorerStat *out_list, int max_count);

const char *gaa_season_champ_round_name(int round);

/* Fictional county creation suite (#697). Mirrors aussies_rules_3d createFictionalClub. */
GaaCustomCounty gaa_season_create_fictional_county(const char *name,
                                                   const char *primary,
                                                   const char *secondary,
                                                   const char *short_name,
                                                   float rating);
int gaa_season_add_custom_county(GaaSeasonState *s, const GaaCustomCounty *county, int slot);
const char *gaa_season_team_name(const GaaSeasonState *s, int team_index);

/* Deterministic text serialization for cross-session persistence. */
int gaa_season_save_text(const GaaSeasonState *s, char *buf, size_t cap);
int gaa_season_load_text(GaaSeasonState *s, const char *text);
int gaa_season_save_file(const GaaSeasonState *s, const char *path);
int gaa_season_load_file(GaaSeasonState *s, const char *path);

#endif
