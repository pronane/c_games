/*
 * Deterministic tactical telemetry exporter for the two native GAA sims.
 *
 * Build this file separately for Gaelic_Football_3d or Hurling_3d with
 * -DSPORT_GAELIC or -DSPORT_HURLING.  It is an observation adapter, not part
 * of either simulation library.  No gameplay state is written here.
 */
#define _POSIX_C_SOURCE 200809L
#include "game.h"
#include "tactical_telemetry.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(SPORT_GAELIC)
#define SPORT_NAME "gaelic"
#define RULESET_NAME "GAA_2025_26"
#define AWAY_SHAPE GAME_TACTIC_HIGH_PRESS
#define SUPPORT_MIN_RANGE 4.5
#define SUPPORT_MAX_RANGE 42.0
#define SUPPORT_MIN_LANE 2.0
#define SUPPORT_MIN_SPACE 3.0
#define CANONICAL_ACTION_TIMING 1
#define ACTION_TIMING_SOURCE "game_apply_canonical_action_timing"
#elif defined(SPORT_HURLING)
#define SPORT_NAME "hurling"
#define RULESET_NAME "GAA_2025_26"
#define AWAY_SHAPE GAME_TACTIC_SWEEPER
#define SUPPORT_MIN_RANGE 5.0
#define SUPPORT_MAX_RANGE 46.0
#define SUPPORT_MIN_LANE 2.0
#define SUPPORT_MIN_SPACE 3.0
#define CANONICAL_ACTION_TIMING 0
#define ACTION_TIMING_SOURCE "game_init_defaults"
#else
#error "Define SPORT_GAELIC or SPORT_HURLING"
#endif

#define ARRAY_LEN(a) ((int)(sizeof(a) / sizeof((a)[0])))

typedef struct RunnerOptions {
    unsigned int seed;
    int hz;
    int ticks;
    int sample_every;
    const char *scenario;
    const char *commit;
    const char *output;
    const char *hash_output;
    int allow_dirty;
    int disable_observations;
} RunnerOptions;

#define OWNERSHIP_EXAMPLE_LIMIT 50

typedef struct OwnershipExample {
    int tick, team, player;
    const char *kind;
    unsigned int owners;
    unsigned int decision_count;
    char intent[64];
    char reason[160];
    char observation_status[40];
    char observation_reason[160];
} OwnershipExample;

typedef struct OwnershipAudit {
    int ticks_evaluated;
    long evaluated_player_ticks;
    long missing_owner_samples;
    long early_return_owner_samples;
    long pending_observation_samples;
    long invalid_observation_status_samples;
    long multiple_owner_samples;
    long multiple_decision_samples;
    long duplicate_decision_observations;
    int example_count;
    OwnershipExample examples[OWNERSHIP_EXAMPLE_LIMIT];
} OwnershipAudit;

static int movement_owner_count(unsigned int owners)
{
    int bit, count = 0;
    for (bit = 0; bit < 16; ++bit)
        if (owners & (1u << bit)) ++count;
    return count;
}

static void record_ownership_violation(OwnershipAudit *audit, int tick, int team, int player,
                                       const char *kind, const TacticalPlayerObservation *observation)
{
    OwnershipExample *example;
    if (audit->example_count >= OWNERSHIP_EXAMPLE_LIMIT) return;
    example = &audit->examples[audit->example_count++];
    example->tick = tick;
    example->team = team;
    example->player = player;
    example->kind = kind;
    example->owners = observation->movement_owners;
    example->decision_count = observation->decision_count;
    snprintf(example->intent, sizeof example->intent, "%s",
             observation->intent ? observation->intent : "unknown");
    snprintf(example->reason, sizeof example->reason, "%s",
             observation->reason ? observation->reason : "no authoritative decision recorded");
    snprintf(example->observation_status, sizeof example->observation_status, "%s",
             tactical_movement_observation_status_name(observation->movement_observation_status));
    snprintf(example->observation_reason, sizeof example->observation_reason, "%s",
             observation->movement_observation_reason ?
             observation->movement_observation_reason : "observation status reason missing");
}

static void audit_ownership_tick(OwnershipAudit *audit, const GameState *game, int tick)
{
    int team, player;
    ++audit->ticks_evaluated;
    for (team = 0; team < 2; ++team) {
        for (player = 0; player < GAME_TEAM_SIZE; ++player) {
            const GamePlayer *member = &game->players[team][player];
            const TacticalPlayerObservation *observation;
            TacticalMovementObservationStatus status;
            unsigned int owners;
            int count;
            int invalid_status = 0;
            int reason_valid;
            if (member->off) continue;
            observation = &member->tactical_observation;
            status = observation->movement_observation_status;
            owners = observation->movement_owners;
            count = movement_owner_count(owners);
            reason_valid = observation->movement_observation_reason &&
                           *observation->movement_observation_reason;
            ++audit->evaluated_player_ticks;
            audit->duplicate_decision_observations += observation->duplicate_decision_observations;
            switch (status) {
                case TACTICAL_MOVEMENT_OBSERVATION_RECORDED:
                    if (!reason_valid || observation->decision_count == 0 || count == 0)
                        invalid_status = 1;
                    break;
                case TACTICAL_MOVEMENT_OBSERVATION_MISSING_AFTER_FULL_TICK:
                    if (!reason_valid || observation->decision_count != 0 || count != 0) {
                        invalid_status = 1;
                    } else {
                        ++audit->missing_owner_samples;
                        record_ownership_violation(audit, tick, team, player,
                                                   "missing_owner", observation);
                    }
                    break;
                case TACTICAL_MOVEMENT_OBSERVATION_NOT_REACHED_EARLY_RETURN:
                    if (!reason_valid || observation->decision_count != 0 || count != 0) {
                        invalid_status = 1;
                    } else {
                        ++audit->early_return_owner_samples;
                        record_ownership_violation(audit, tick, team, player,
                                                   "owner_unmeasurable_early_return", observation);
                    }
                    break;
                case TACTICAL_MOVEMENT_OBSERVATION_PENDING:
                    ++audit->pending_observation_samples;
                    record_ownership_violation(audit, tick, team, player,
                                               "pending_observation_status", observation);
                    break;
                default:
                    invalid_status = 1;
                    break;
            }
            if (invalid_status) {
                ++audit->invalid_observation_status_samples;
                record_ownership_violation(audit, tick, team, player,
                                           "invalid_observation_status", observation);
            }
            if (count > 1) {
                ++audit->multiple_owner_samples;
                record_ownership_violation(audit, tick, team, player, "multiple_owners", observation);
            }
            if (observation->decision_count > 1) {
                ++audit->multiple_decision_samples;
                record_ownership_violation(audit, tick, team, player, "multiple_decisions", observation);
            }
        }
    }
}

static int disabled_observations_are_clean(const GameState *game)
{
    int team, player;
    for (team = 0; team < 2; ++team) {
        for (player = 0; player < GAME_TEAM_SIZE; ++player) {
            const TacticalPlayerObservation *observation =
                &game->players[team][player].tactical_observation;
            if (observation->enabled || observation->valid || observation->decision_count ||
                observation->duplicate_decision_observations || observation->movement_owners ||
                observation->physics_owners ||
                observation->movement_observation_status != TACTICAL_MOVEMENT_OBSERVATION_DISABLED ||
                !observation->movement_observation_reason ||
                strcmp(observation->movement_observation_reason,
                       "tactical observations disabled") != 0)
                return 0;
        }
    }
    return 1;
}

static void write_owners(FILE *out, unsigned int bits, int physics);
static void json_string(FILE *out, const char *text);

static void write_ownership_audit(FILE *out, const OwnershipAudit *audit)
{
    int index;
    long violation_count = audit->missing_owner_samples +
                           audit->early_return_owner_samples +
                           audit->pending_observation_samples +
                           audit->invalid_observation_status_samples +
                           audit->multiple_owner_samples + audit->multiple_decision_samples;
    fprintf(out, ",\"ownership_audit\":{\"schema\":\"arena-tactical-ownership-audit-v1\","
                 "\"coverage\":\"all_simulation_ticks\",\"ticks_evaluated\":%d,"
                 "\"evaluated_player_ticks\":%ld,\"missing_owner_samples\":%ld,"
                 "\"early_return_owner_samples\":%ld,\"pending_observation_samples\":%ld,"
                 "\"invalid_observation_status_samples\":%ld,"
                 "\"multiple_owner_samples\":%ld,\"multiple_decision_samples\":%ld,"
                 "\"decision_multiplicity_status\":\"measured\","
                 "\"duplicate_decision_observations\":%ld,\"violations\":[",
            audit->ticks_evaluated, audit->evaluated_player_ticks,
            audit->missing_owner_samples, audit->early_return_owner_samples,
            audit->pending_observation_samples, audit->invalid_observation_status_samples,
            audit->multiple_owner_samples, audit->multiple_decision_samples,
            audit->duplicate_decision_observations);
    for (index = 0; index < audit->example_count; ++index) {
        const OwnershipExample *example = &audit->examples[index];
        if (index) fputc(',', out);
        fprintf(out, "{\"tick\":%d,\"player_id\":\"%d-%d\",\"kind\":\"%s\",\"owners\":",
                example->tick, example->team, example->player, example->kind);
        write_owners(out, example->owners, 0);
        fprintf(out, ",\"decision_count\":%u,\"intent\":", example->decision_count);
        json_string(out, example->intent);
        fputs(",\"reason\":", out); json_string(out, example->reason);
        fputs(",\"observation_status\":", out); json_string(out, example->observation_status);
        fputs(",\"observation_reason\":", out); json_string(out, example->observation_reason);
        fputc('}', out);
    }
    fprintf(out, "],\"violation_examples_truncated\":%s}",
            violation_count > audit->example_count ? "true" : "false");
}

static int copy_stream(FILE *destination, FILE *source)
{
    char buffer[16384];
    size_t count;
    if (fflush(source) != 0 || ferror(source) || fseek(source, 0, SEEK_SET) != 0) return 0;
    while ((count = fread(buffer, 1, sizeof buffer, source)) > 0)
        if (fwrite(buffer, 1, count, destination) != count) return 0;
    return !ferror(source) && !ferror(destination);
}

#if defined(__clang__)
#define COMPILER_NAME "clang"
#define STRINGIFY_INNER(x) #x
#define STRINGIFY(x) STRINGIFY_INNER(x)
#define COMPILER_VERSION STRINGIFY(__clang_major__) "." STRINGIFY(__clang_minor__) "." STRINGIFY(__clang_patchlevel__)
#elif defined(__GNUC__)
#define COMPILER_NAME "GCC"
#define STRINGIFY_INNER(x) #x
#define STRINGIFY(x) STRINGIFY_INNER(x)
#define COMPILER_VERSION STRINGIFY(__GNUC__) "." STRINGIFY(__GNUC_MINOR__) "." STRINGIFY(__GNUC_PATCHLEVEL__)
#else
#define COMPILER_NAME "unknown-c99-compiler"
#define COMPILER_VERSION "unknown"
#endif

#if defined(__linux__)
#define PLATFORM_OS "linux"
#elif defined(__APPLE__)
#define PLATFORM_OS "macos"
#elif defined(_WIN32)
#define PLATFORM_OS "windows"
#else
#define PLATFORM_OS "unknown"
#endif

#if defined(__x86_64__) || defined(_M_X64)
#define PLATFORM_ARCH "x86_64"
#elif defined(__aarch64__) || defined(_M_ARM64)
#define PLATFORM_ARCH "arm64"
#elif defined(__i386__) || defined(_M_IX86)
#define PLATFORM_ARCH "x86"
#else
#define PLATFORM_ARCH "unknown"
#endif

static int invalid_number = 0;

static void json_string(FILE *out, const char *text)
{
    const unsigned char *p = (const unsigned char *)(text ? text : "");
    fputc('"', out);
    while (*p) {
        switch (*p) {
            case '"': fputs("\\\"", out); break;
            case '\\': fputs("\\\\", out); break;
            case '\b': fputs("\\b", out); break;
            case '\f': fputs("\\f", out); break;
            case '\n': fputs("\\n", out); break;
            case '\r': fputs("\\r", out); break;
            case '\t': fputs("\\t", out); break;
            default:
                if (*p < 0x20) fprintf(out, "\\u%04x", (unsigned int)*p);
                else fputc(*p, out);
                break;
        }
        ++p;
    }
    fputc('"', out);
}

static void json_number(FILE *out, double value)
{
    if (!isfinite(value)) {
        invalid_number = 1;
        fputs("null", out);
    } else {
        /* Nine significant digits round-trip an IEEE-754 binary32. */
        fprintf(out, "%.9g", value);
    }
}

static void json_id(FILE *out, int team, int player)
{
    fprintf(out, "\"%d-%d\"", team, player);
}

static float distance(float ax, float az, float bx, float bz)
{
    return sqrtf((ax - bx) * (ax - bx) + (az - bz) * (az - bz));
}

static float segment_distance(float px, float pz, float ax, float az,
                              float bx, float bz)
{
    float dx = bx - ax, dz = bz - az;
    float length2 = dx * dx + dz * dz;
    float t;
    if (length2 <= 1e-12f) return distance(px, pz, ax, az);
    t = ((px - ax) * dx + (pz - az) * dz) / length2;
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    return distance(px, pz, ax + t * dx, az + t * dz);
}

static const char *target_status_name(TacticalTargetStatus status)
{
    switch (status) {
        case TACTICAL_TARGET_OBSERVED: return "observed";
        case TACTICAL_TARGET_DIRECTION_ONLY: return "direction_only";
        case TACTICAL_TARGET_NOT_APPLICABLE: return "not_applicable";
        default: return "missing";
    }
}

static const char *assignment_status_name(TacticalAssignmentStatus status)
{
    switch (status) {
        case TACTICAL_ASSIGNMENT_OBSERVED: return "observed";
        case TACTICAL_ASSIGNMENT_NOT_APPLICABLE: return "not_applicable";
        case TACTICAL_ASSIGNMENT_UNAVAILABLE: return "unavailable";
        default: return "missing";
    }
}

static const char *phase_name(const GameState *game)
{
    if (game->restart_pending) return "restart";
    if (game->throw_in_active) return "throw_in";
    if (game->ball_team >= 0) return "live";
    return "loose";
}

static void write_owners(FILE *out, unsigned int bits, int physics)
{
    int bit;
    int first = 1;
    fputc('[', out);
    for (bit = 0; bit <= 20; ++bit) {
        unsigned int mask = 1u << bit;
        if (!(bits & mask)) continue;
        if (physics ? bit < 16 : bit >= 16) continue;
        if (!first) fputc(',', out);
        json_string(out, tactical_owner_name(mask));
        first = 0;
    }
    fputc(']', out);
}

static void write_point(FILE *out, float x, float z)
{
    fputs("{\"x\":", out); json_number(out, x);
    fputs(",\"z\":", out); json_number(out, z); fputc('}', out);
}

static void write_observation(FILE *out, const GameState *game,
                              const GamePlayer *player)
{
    const TacticalPlayerObservation *obs = &player->tactical_observation;
    if (player->off) {
        fputs("\"intent\":\"off_field\"", out);
        fputs(",\"reason\":\"authoritative inactive player state\"", out);
        fprintf(out, ",\"decision_tick\":%u,\"decision_age_ticks\":0", game->tactical_tick);
        fputs(",\"target_status\":\"not_applicable\",\"target\":null,\"aim\":null", out);
        fputs(",\"assignment_status\":\"not_applicable\",\"target_player\":null", out);
        fputs(",\"movement_owners\":[]", out);
        fprintf(out, ",\"decision_count\":%u,\"duplicate_decision_observations\":%u",
                obs->decision_count, obs->duplicate_decision_observations);
        fputs(",\"movement_observation_status\":\"not_applicable\""
              ",\"movement_observation_reason\":\"authoritative inactive player state\"", out);
        fputs(",\"physics_owners\":", out); write_owners(out, obs->physics_owners, 1);
        return;
    }
    const char *intent = obs->valid && obs->intent ? obs->intent : "unknown";
    const char *reason = !obs->enabled ? "tactical observations disabled" :
                         obs->valid && obs->reason ? obs->reason :
                         "no authoritative decision recorded";
    TacticalTargetStatus target_status = obs->valid ? obs->target_status : TACTICAL_TARGET_MISSING;
    TacticalAssignmentStatus assignment_status = obs->valid ? obs->assignment_status :
                                                              TACTICAL_ASSIGNMENT_MISSING;
    fputs("\"intent\":", out); json_string(out, intent);
    fputs(",\"reason\":", out); json_string(out, reason);
    fprintf(out, ",\"decision_tick\":%u", obs->valid ? obs->decision_tick : 0u);
    fprintf(out, ",\"decision_age_ticks\":%u",
            obs->valid && game->tactical_tick > obs->decision_tick ?
            game->tactical_tick - obs->decision_tick : 0u);
    fputs(",\"target_status\":", out); json_string(out, target_status_name(target_status));
    fputs(",\"target\":", out);
    if (obs->valid && target_status == TACTICAL_TARGET_OBSERVED)
        write_point(out, obs->target_x, obs->target_z);
    else
        fputs("null", out);
    fputs(",\"aim\":", out);
    if (obs->valid && target_status == TACTICAL_TARGET_DIRECTION_ONLY)
        write_point(out, obs->aim_x, obs->aim_z);
    else
        fputs("null", out);
    fputs(",\"assignment_status\":", out); json_string(out, assignment_status_name(assignment_status));
    fputs(",\"target_player\":", out);
    if (obs->valid && assignment_status == TACTICAL_ASSIGNMENT_OBSERVED &&
        obs->target_team >= 0 && obs->target_player >= 0) {
        fputs("{\"team\":", out); fprintf(out, "%d", obs->target_team);
        fputs(",\"id\":", out); json_id(out, obs->target_team, obs->target_player); fputc('}', out);
    } else {
        fputs("null", out);
    }
    fputs(",\"movement_owners\":", out); write_owners(out, obs->movement_owners, 0);
    fprintf(out, ",\"decision_count\":%u,\"duplicate_decision_observations\":%u",
            obs->decision_count, obs->duplicate_decision_observations);
    fputs(",\"movement_observation_status\":", out);
    json_string(out, tactical_movement_observation_status_name(obs->movement_observation_status));
    fputs(",\"movement_observation_reason\":", out);
    json_string(out, obs->movement_observation_reason);
    fputs(",\"physics_owners\":", out); write_owners(out, obs->physics_owners, 1);
}

static void write_nearest_and_pressure(FILE *out, const GameState *game, int team, int player)
{
    int t, p;
    int found = 0;
    int nearest_team = -1, nearest_player = -1;
    float nearest = 0.0f;
    int within5 = 0, within10 = 0;
    const GamePlayer *subject = &game->players[team][player];
    for (t = 0; t < 2; ++t) {
        if (t == team) continue;
        for (p = 0; p < GAME_TEAM_SIZE; ++p) {
            const GamePlayer *other = &game->players[t][p];
            float d;
            if (other->off) continue;
            d = distance(subject->x, subject->z, other->x, other->z);
            if (d <= 5.0f) ++within5;
            if (d <= 10.0f) ++within10;
            if (!found || d < nearest) {
                found = 1; nearest = d; nearest_team = t; nearest_player = p;
            }
        }
    }
    fputs("\"nearest_opponent\":", out);
    if (found) {
        fputs("{\"team\":", out); fprintf(out, "%d", nearest_team);
        fputs(",\"id\":", out); json_id(out, nearest_team, nearest_player);
        fputs(",\"distance_m\":", out); json_number(out, nearest); fputc('}', out);
    } else fputs("null", out);
    fputs(",\"pressure\":{\"nearest_opponent_m\":", out);
    if (found) json_number(out, nearest); else fputs("null", out);
    fprintf(out, ",\"opponents_within_5m\":%d,\"opponents_within_10m\":%d}", within5, within10);
}

static void write_support_options(FILE *out, const GameState *game, int team, int player)
{
    int p, t, q;
    int carrier = game->ball_team == team && game->ball_player == player;
    const GamePlayer *subject = &game->players[team][player];
    fputs("\"support_options_status\":", out);
    json_string(out, carrier ? "observed" : "not_applicable");
    fputs(",\"support_options\":[", out);
    if (carrier) {
        int first = 1;
        for (p = 0; p < GAME_TEAM_SIZE; ++p) {
            const GamePlayer *mate = &game->players[team][p];
            float d, lane = 1e9f, space = 1e9f;
            int useful, opponents = 0, unopposed;
            if (p == player || mate->off) continue;
            d = distance(subject->x, subject->z, mate->x, mate->z);
            for (t = 0; t < 2; ++t) {
                if (t == team) continue;
                for (q = 0; q < GAME_TEAM_SIZE; ++q) {
                    const GamePlayer *opponent = &game->players[t][q];
                    float value;
                    if (opponent->off) continue;
                    ++opponents;
                    value = segment_distance(opponent->x, opponent->z,
                                             subject->x, subject->z, mate->x, mate->z);
                    if (value < lane) lane = value;
                    value = distance(opponent->x, opponent->z, mate->x, mate->z);
                    if (value < space) space = value;
                }
            }
            unopposed = opponents == 0;
            useful = !unopposed && d >= SUPPORT_MIN_RANGE && d <= SUPPORT_MAX_RANGE &&
                     lane >= SUPPORT_MIN_LANE && space >= SUPPORT_MIN_SPACE;
            if (!first) fputc(',', out);
            fputs("{\"team\":", out); fprintf(out, "%d", team);
            fputs(",\"id\":", out); json_id(out, team, p);
            fputs(",\"distance_m\":", out); json_number(out, d);
            fputs(",\"lane_clearance_m\":", out);
            if (unopposed) fputs("null", out); else json_number(out, lane);
            fputs(",\"receiver_space_m\":", out);
            if (unopposed) fputs("null", out); else json_number(out, space);
            fprintf(out, ",\"unopposed\":%s,\"useful\":%s}",
                    unopposed ? "true" : "false", useful ? "true" : "false");
            first = 0;
        }
    }
    fputc(']', out);
}

/* Write a sample with velocity calculated from the last emitted authoritative
 * positions.  This is deliberately separate from write_player's static data. */
static void write_sample(FILE *out, const GameState *game,
                         float previous[2][GAME_TEAM_SIZE][2], int previous_tick,
                         int tick, int hz, const char *phase, const char *previous_phase,
                         int previous_possession_team, int previous_possession_player)
{
    int t, p;
    int phase_changed = strcmp(phase, previous_phase) != 0;
    int possession_changed = game->ball_team != previous_possession_team ||
                             game->ball_player != previous_possession_player;
    float dt = (float)(tick - previous_tick) / (float)hz;
    fprintf(out, "{\"type\":\"sample\",\"tick\":%d,\"time_seconds\":", tick);
    json_number(out, (double)tick / (double)hz);
    fputs(",\"phase\":", out); json_string(out, phase);
    fputs(",\"transition_phase\":", out);
    json_string(out, phase_changed && possession_changed ? "phase_and_possession_change" :
                phase_changed ? "phase_change" : possession_changed ? "possession_change" : "steady");
    fputs(",\"transition_types\":[", out);
    if (phase_changed) json_string(out, "phase");
    if (possession_changed) {
        if (phase_changed) fputc(',', out);
        json_string(out, "possession");
    }
    fputs("]", out);
    fputs(",\"previous_phase\":", out); json_string(out, previous_phase);
    fputs(",\"previous_possession_team\":", out);
    if (previous_possession_team >= 0) fprintf(out, "%d", previous_possession_team); else fputs("null", out);
    fputs(",\"previous_possession_player\":", out);
    if (previous_possession_team >= 0 && previous_possession_player >= 0)
        json_id(out, previous_possession_team, previous_possession_player);
    else fputs("null", out);
    fputs(",\"event\":", out); json_string(out, game_event_text(game->event));
    fputs(",\"ball\":{\"x\":", out); json_number(out, game->ball.x);
    fputs(",\"y\":", out); json_number(out, game->ball.height);
    fputs(",\"z\":", out); json_number(out, game->ball.z);
    fputs(",\"vx\":", out); json_number(out, game->ball.velocity_x);
    fputs(",\"vy\":", out); json_number(out, game->ball.velocity_y);
    fputs(",\"vz\":", out); json_number(out, game->ball.velocity_z);
    fputs(",\"possession_team\":", out);
    if (game->ball_team >= 0) fprintf(out, "%d", game->ball_team); else fputs("null", out);
    fputs(",\"possession_player\":", out);
    if (game->ball_team >= 0 && game->ball_player >= 0)
        json_id(out, game->ball_team, game->ball_player);
    else fputs("null", out);
    fprintf(out, ",\"in_flight\":%s}", game->ball.in_flight ? "true" : "false");
    fputs(",\"players\":[", out);
    for (t = 0; t < 2; ++t) {
        for (p = 0; p < GAME_TEAM_SIZE; ++p) {
            const GamePlayer *player = &game->players[t][p];
            float vx = dt > 0.0f ? (player->x - previous[t][p][0]) / dt : 0.0f;
            float vz = dt > 0.0f ? (player->z - previous[t][p][1]) / dt : 0.0f;
            if (t || p) fputc(',', out);
            /* Inline the common player record so velocity uses this sample's dt. */
            fputs("{\"id\":", out); json_id(out, t, p);
            fprintf(out, ",\"team\":%d,\"number\":%d,\"role\":", t, p + 1);
            json_string(out, game_player_role(p));
            fprintf(out, ",\"active\":%s", player->off ? "false" : "true");
            fputs(",\"x\":", out); json_number(out, player->x);
            fputs(",\"z\":", out); json_number(out, player->z);
            fputs(",\"vx\":", out); json_number(out, vx);
            fputs(",\"vz\":", out); json_number(out, vz);
            fputs(",\"velocity_source\":\"sampled_authoritative_position_delta\"", out);
            fprintf(out, ",\"velocity_window_ticks\":%d", tick - previous_tick);
            fprintf(out, ",\"has_possession\":%s",
                    game->ball_team == t && game->ball_player == p ? "true" : "false");
            fputc(',', out); write_observation(out, game, player);
            fputc(',', out); write_nearest_and_pressure(out, game, t, p);
            fputc(',', out); write_support_options(out, game, t, p);
            fputc('}', out);
        }
    }
    fputs("]}", out);
    fputc('\n', out);
    for (t = 0; t < 2; ++t)
        for (p = 0; p < GAME_TEAM_SIZE; ++p) {
            previous[t][p][0] = game->players[t][p].x;
            previous[t][p][1] = game->players[t][p].z;
        }
}

static int parse_int(const char *text, int *value)
{
    char *end = NULL;
    long parsed;
    errno = 0;
    parsed = strtol(text, &end, 10);
    if (errno || !end || *end || parsed < 0 || parsed > 100000000L) return 0;
    *value = (int)parsed;
    return 1;
}

static int parse_options(int argc, char **argv, RunnerOptions *options)
{
    int i;
    memset(options, 0, sizeof *options);
    options->seed = 11u;
    options->hz = 30;
    options->ticks = 1350;
    options->sample_every = 15;
    options->scenario = "open-play";
    options->commit = "unknown";
    options->output = "-";
    for (i = 1; i < argc; ++i) {
        int value;
        if (!strcmp(argv[i], "--seed") && i + 1 < argc) {
            if (!parse_int(argv[++i], &value)) return 0;
            options->seed = (unsigned int)value;
        } else if (!strcmp(argv[i], "--hz") && i + 1 < argc) {
            if (!parse_int(argv[++i], &value) || value <= 0 || value > 1000) return 0;
            options->hz = value;
        } else if (!strcmp(argv[i], "--ticks") && i + 1 < argc) {
            if (!parse_int(argv[++i], &value) || value <= 0) return 0;
            options->ticks = value;
        } else if (!strcmp(argv[i], "--sample-every") && i + 1 < argc) {
            if (!parse_int(argv[++i], &value) || value <= 0) return 0;
            options->sample_every = value;
        } else if (!strcmp(argv[i], "--scenario") && i + 1 < argc) {
            options->scenario = argv[++i];
        } else if (!strcmp(argv[i], "--commit") && i + 1 < argc) {
            options->commit = argv[++i];
        } else if (!strcmp(argv[i], "--out") && i + 1 < argc) {
            options->output = argv[++i];
        } else if (!strcmp(argv[i], "--hash-out") && i + 1 < argc) {
            options->hash_output = argv[++i];
        } else if (!strcmp(argv[i], "--disable-observations")) {
            options->disable_observations = 1;
        } else if (!strcmp(argv[i], "--allow-dirty-diagnostic")) {
            options->allow_dirty = 1;
        } else {
            return 0;
        }
    }
    return options->sample_every <= options->ticks;
}

static int scenario_known(const RunnerOptions *options)
{
    const char *s = options->scenario;
    if (!strcmp(s, "open-play") || !strcmp(s, "throw-in") ||
        !strcmp(s, "scripted-human") || !strcmp(s, "role-profiles")) return 1;
#if defined(SPORT_GAELIC)
    if (!strcmp(s, "adapter-only")) return 1;
    if (!strcmp(s, "core-spacing"))
        return options->seed == 11u || options->seed == 42u || options->seed == 123u;
#endif
#if defined(SPORT_HURLING)
    if (!strcmp(s, "sweeper-press")) return 1;
#endif
    return 0;
}

static void scripted_input(GameInput *input, int tick)
{
    static const float directions[6][2] = {
        {1.0f, 0.0f}, {0.0f, 1.0f}, {-1.0f, 0.0f},
        {0.0f, 0.0f}, {0.0f, -1.0f}, {1.0f, 0.0f}
    };
    int zero = tick - 1;
    int phase = (zero / 180) % 6;
    memset(input, 0, sizeof *input);
    input->move_x = directions[phase][0];
    input->move_z = directions[phase][1];
    input->sprint = phase < 3;
    input->kick = phase == 3 && zero % 180 == 30;
    input->power = 0.7f;
    input->handpass = zero % 600 == 420;
    input->tackle = zero % 240 == 120;
}

/* Fixed commands only: user-controlled values are never interpolated into a
 * shell command. Run from any directory inside the repository worktree. */
static int read_git_head(char output[41])
{
    char buffer[128];
    FILE *pipe = popen("git rev-parse HEAD 2>/dev/null", "r");
    int ok;
    if (!pipe) return 0;
    ok = fgets(buffer, sizeof buffer, pipe) != NULL;
    if (pclose(pipe) != 0) ok = 0;
    if (!ok) return 0;
    buffer[strcspn(buffer, "\r\n")] = '\0';
    if (strlen(buffer) != 40) return 0;
    memcpy(output, buffer, 41);
    return 1;
}

static int read_git_dirty(int *dirty)
{
    char buffer[4096];
    size_t bytes = 0;
    FILE *pipe = popen("git status --porcelain=v1 --untracked-files=all 2>/dev/null", "r");
    int status;
    if (!pipe) return 0;
    while (fgets(buffer, sizeof buffer, pipe)) bytes += strlen(buffer);
    status = pclose(pipe);
    if (status != 0) return 0;
    *dirty = bytes > 0;
    return 1;
}

static int verify_worktree(const RunnerOptions *options, int *dirty)
{
    char actual[41];
    if (!read_git_head(actual)) {
        fprintf(stderr, "cannot verify source commit: run inside a Git worktree\n");
        return 0;
    }
    if (strcmp(actual, options->commit)) {
        fprintf(stderr, "source commit %s does not match HEAD %s\n", options->commit, actual);
        return 0;
    }
    if (!read_git_dirty(dirty)) {
        fprintf(stderr, "cannot verify worktree cleanliness\n");
        return 0;
    }
    if (*dirty && !options->allow_dirty) {
        fprintf(stderr, "worktree is dirty; use --allow-dirty-diagnostic for non-acceptance diagnostics\n");
        return 0;
    }
    return 1;
}

int main(int argc, char **argv)
{
    RunnerOptions options;
    GameState game;
    FILE *out;
    FILE *hash_out = NULL;
    FILE *header = NULL, *samples = NULL;
    OwnershipAudit audit = { 0 };
    float previous[2][GAME_TEAM_SIZE][2];
    int tick, t, p;
    int previous_tick = 0;
    int zero_human_inputs, scripted_human, starts_with_throw_in;
    int worktree_dirty = 0;
    int previous_possession_team, previous_possession_player;
    GameInput home_script = { 0 }, away_script = { 0 };
    const GameInput *home_input = NULL, *away_input = NULL;
    char previous_phase[32] = "initial";
    if (!parse_options(argc, argv, &options) || !scenario_known(&options)) {
        fprintf(stderr, "usage: %s [--seed N] [--hz N] [--ticks N] [--sample-every N] "
                        "[--scenario NAME] [--commit SHA] [--out PATH|-] "
                        "[--hash-out PATH] [--disable-observations] "
                        "[--allow-dirty-diagnostic]\n", argv[0]);
        return 2;
    }
    out = strcmp(options.output, "-") ? fopen(options.output, "w") : stdout;
    if (!out) {
        fprintf(stderr, "cannot open %s: %s\n", options.output, strerror(errno));
        return 2;
    }
    /* Check after opening the output so a new unignored in-worktree artifact
     * cannot be omitted from the cleanliness result. */
    if (!verify_worktree(&options, &worktree_dirty)) {
        if (out != stdout) fclose(out);
        return 2;
    }
    /* Buffer header and samples separately so the completed all-tick audit can
     * be written into the header without a second simulation or a sidecar. */
    header = tmpfile();
    samples = tmpfile();
    if (!header || !samples) {
        fprintf(stderr, "cannot create temporary telemetry streams\n");
        if (header) fclose(header);
        if (samples) fclose(samples);
        if (out != stdout) fclose(out);
        return 1;
    }
    zero_human_inputs = !strcmp(options.scenario, "core-spacing");
    scripted_human = !strcmp(options.scenario, "scripted-human");
    starts_with_throw_in = !strcmp(options.scenario, "throw-in");
    if (zero_human_inputs) {
        home_input = &home_script;
        away_input = &away_script;
    } else if (scripted_human) {
        home_input = &home_script;
    }
    game_init(&game);
    game.rng = options.seed;
    game_set_tactical_observations_enabled(&game, !options.disable_observations);
    game.tactical_ai = 1;
    game.ai_support = strcmp(options.scenario, "adapter-only") != 0;
    game.use_role_profiles = !strcmp(options.scenario, "role-profiles");
#if defined(SPORT_GAELIC)
    game_apply_canonical_action_timing();
#endif
#if defined(SPORT_GAELIC)
    game.enforce_three_v_three = 1;
    if (zero_human_inputs) {
        int shape = options.seed == 11u ? 0 : options.seed == 42u ? 1 : 2;
        game_set_tactical_shape(&game, 0, shape);
        game_set_tactical_shape(&game, 1, (shape + 1) % 3);
    } else if (!strcmp(options.scenario, "role-profiles")) {
        game_set_tactical_shape(&game, 0, GAME_TACTIC_TRADITIONAL);
        game_set_tactical_shape(&game, 1, AWAY_SHAPE);
    }
    if (starts_with_throw_in) game.throw_in_enforce = 1;
#endif
#if defined(SPORT_HURLING)
    if (!strcmp(options.scenario, "sweeper-press")) {
        game_set_tactical_shape(&game, 0, GAME_TACTIC_SWEEPER);
        game_set_tactical_shape(&game, 1, GAME_TACTIC_PRESS);
    } else if (!strcmp(options.scenario, "role-profiles")) {
        game_set_tactical_shape(&game, 0, GAME_TACTIC_TRADITIONAL);
        game_set_tactical_shape(&game, 1, AWAY_SHAPE);
    }
    if (starts_with_throw_in) game.throw_in_enforce = 1;
#endif
    if (starts_with_throw_in) game_start_half(&game, 1);
    previous_possession_team = game.ball_team;
    previous_possession_player = game.ball_player;
    for (t = 0; t < 2; ++t)
        for (p = 0; p < GAME_TEAM_SIZE; ++p) {
            previous[t][p][0] = game.players[t][p].x;
            previous[t][p][1] = game.players[t][p].z;
        }
    fputs("{\"schema\":\"arena-match-telemetry-v1\",\"sport\":", header);
    json_string(header, SPORT_NAME);
    fputs(",\"scenario\":", header); json_string(header, options.scenario);
    fputs(",\"ruleset\":", header); json_string(header, RULESET_NAME);
    fprintf(header, ",\"seed\":%u,\"ticks\":%d,\"tick_hz\":%d,\"sample_hz\":", options.seed,
            options.ticks, options.hz);
    json_number(header, (double)options.hz / (double)options.sample_every);
    fprintf(header, ",\"expected_active_players\":%d,\"expected_roster_players\":%d",
            2 * GAME_TEAM_SIZE, 2 * GAME_TEAM_SIZE);
    fputs(",\"velocity_source\":\"sampled_authoritative_position_delta\"", header);
    fputs(",\"intent_source\":\"authoritative_simulation_observation\"", header);
    fputs(",\"geometry_source\":\"recorded_positions\"", header);
    fputs(",\"source_commit\":", header); json_string(header, options.commit);
    fprintf(header, ",\"configuration\":{\"cpu_vs_cpu\":%s,\"zero_input_human\":%s,\"scripted_human\":%s,\"tactical_ai\":true,\"ai_support\":%s,\"use_role_profiles\":%s,\"canonical_action_timing\":%s,\"action_timing_source\":\"%s\",\"starts_with_throw_in\":%s,\"scenario_preset\":",
            home_input || away_input ? "false" : "true",
            zero_human_inputs ? "true" : "false", scripted_human ? "true" : "false",
            game.ai_support ? "true" : "false", game.use_role_profiles ? "true" : "false",
            CANONICAL_ACTION_TIMING ? "true" : "false", ACTION_TIMING_SOURCE,
            starts_with_throw_in ? "true" : "false");
    json_string(header, options.scenario);
    fprintf(header, ",\"observations_enabled\":%s",
            options.disable_observations ? "false" : "true");
    fputs(",\"input_script\":", header);
    json_string(header, scripted_human ? "captureIntent-v1-native-v1" : zero_human_inputs ? "zero-v1" : "cpu-v1");
    fputs(",\"home_shape\":", header);
    json_string(header, game_tactical_shape_name(game.tactical_shape[0]));
    fputs(",\"away_shape\":", header); json_string(header, game_tactical_shape_name(game.tactical_shape[1]));
    fprintf(header, ",\"sample_every_ticks\":%d", options.sample_every);
    fprintf(header, ",\"build_system\":\"c99-shared-simulation-library\""
                 ",\"platform\":{\"os\":\"%s\",\"arch\":\"%s\"}"
                 ",\"tool\":{\"compiler\":\"%s\",\"version\":\"%s\"}",
            PLATFORM_OS, PLATFORM_ARCH, COMPILER_NAME, COMPILER_VERSION);
    fprintf(header, ",\"provenance\":{\"source_commit\":\"%s\","
                 "\"worktree_dirty\":%s,\"worktree_verified_clean\":%s,"
                 "\"diagnostic_only\":%s}}",
            options.commit, worktree_dirty ? "true" : "false",
            worktree_dirty ? "false" : "true", worktree_dirty ? "true" : "false");
    if (options.hash_output) {
        hash_out = strcmp(options.hash_output, "-") ? fopen(options.hash_output, "w") : out;
        if (!hash_out) {
            fprintf(stderr, "cannot open game-state hash output\n");
            fclose(header);
            fclose(samples);
            if (out != stdout) fclose(out);
            return 1;
        }
    }
    for (tick = 1; tick <= options.ticks; ++tick) {
        const char *phase;
        if (scripted_human) scripted_input(&home_script, tick);
        game_update_two(&game, home_input, away_input, 1.0f / (float)options.hz);
        if (options.disable_observations) {
            if (!disabled_observations_are_clean(&game)) {
                fprintf(stderr, "observation disabling failed at tick %d\n", tick);
                fclose(header);
                fclose(samples);
                if (hash_out && hash_out != out) fclose(hash_out);
                if (out != stdout) fclose(out);
                return 1;
            }
        } else {
            audit_ownership_tick(&audit, &game, tick);
        }
        if (options.hash_output) {
            if (hash_out) {
                fprintf(hash_out, "%u %08x\n", tick, game_state_hash(&game));
            } else {
                fprintf(stderr, "cannot open game-state hash output\n");
                fclose(header);
                fclose(samples);
                if (out != stdout) fclose(out);
                return 1;
            }
        }
        if ((tick - 1) % options.sample_every != 0) continue;
        phase = phase_name(&game);
        write_sample(samples, &game, previous, previous_tick, tick, options.hz,
                     phase, previous_phase, previous_possession_team, previous_possession_player);
        previous_tick = tick;
        previous_possession_team = game.ball_team;
        previous_possession_player = game.ball_player;
        snprintf(previous_phase, sizeof previous_phase, "%s", phase);
    }
    if (options.disable_observations) {
        fputs(",\"ownership_audit\":{\"schema\":\"arena-tactical-ownership-audit-v1\","
              "\"coverage\":\"observations_disabled\",\"ticks_evaluated\":0,"
              "\"evaluated_player_ticks\":0,\"missing_owner_samples\":0,"
              "\"early_return_owner_samples\":0,\"pending_observation_samples\":0,"
              "\"invalid_observation_status_samples\":0,"
              "\"multiple_owner_samples\":0,\"multiple_decision_samples\":null,"
              "\"decision_multiplicity_status\":\"not_measured\","
              "\"duplicate_decision_observations\":0,\"violations\":[],"
              "\"violation_examples_truncated\":false}", header);
    } else {
        write_ownership_audit(header, &audit);
    }
    fputs("}\n", header);
    if (invalid_number || fflush(header) != 0 || ferror(header) ||
        fflush(samples) != 0 || ferror(samples) ||
        !copy_stream(out, header) || !copy_stream(out, samples) ||
        fflush(out) != 0 || ferror(out)) {
        fprintf(stderr, "telemetry export failed: non-finite value or output error\n");
        fclose(header);
        fclose(samples);
        if (out != stdout) fclose(out);
        return 1;
    }
    fclose(header);
    fclose(samples);
    if (hash_out && hash_out != out && fclose(hash_out) != 0) return 1;
    if (out != stdout && fclose(out) != 0) return 1;
    return 0;
}
