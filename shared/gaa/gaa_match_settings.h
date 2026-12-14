/* Per-match settings shared by Hurling and Gaelic Football (#825).
 *
 * The two games had no difficulty setting and no per-match settings screen:
 * CPU reaction, tackle commit and error were single hard-coded values, and the
 * assists were ungrouped toggles. This struct is the one place those choices
 * live: seeded (a match can be replayed exactly), hashable (a run can prove
 * which settings produced it), versioned (saves migrate), and saved with the
 * season file.
 *
 * Three difficulty tiers, named for UI parity with the aussie rules game
 * (rookie / club / afl), scale ONLY CPU behaviour - reaction time, tackle
 * commit delay, pass/shot error, pressing budget and stamina drain. Rules and
 * physics never change with difficulty. The default tier (afl) is exactly
 * today's behaviour; it is not tuned here.
 *
 * Three assist profiles group the helpers the games already have: Arcade (all
 * on), Standard (today's defaults), Simulation (none).
 */
#ifndef GAA_MATCH_SETTINGS_H
#define GAA_MATCH_SETTINGS_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define GAA_MATCH_SETTINGS_VERSION 1

typedef enum GaaDifficulty {
    GAA_DIFFICULTY_ROOKIE = 0,
    GAA_DIFFICULTY_CLUB = 1,
    GAA_DIFFICULTY_AFL = 2,   /* the default: today's behaviour */
    GAA_DIFFICULTY_COUNT
} GaaDifficulty;

typedef enum GaaAssistProfile {
    GAA_ASSISTS_ARCADE = 0,
    GAA_ASSISTS_STANDARD = 1, /* the default: today's defaults */
    GAA_ASSISTS_SIMULATION = 2,
    GAA_ASSISTS_COUNT
} GaaAssistProfile;

typedef struct GaaMatchSettings {
    int version;
    unsigned int seed;
    GaaDifficulty difficulty;
    GaaAssistProfile assists;
    int match_minutes;       /* per half (35 default) */
    int wind;                /* 0 off, 1 on; default 1 = today's weather wind */
    int referee_strictness;  /* 0 lenient, 1 normal (today), 2 strict */
    int camera_preset;       /* game-defined; 0 = the game's default camera */
    int hook_block_assist;   /* additive hurling-only option; 0 off */
} GaaMatchSettings;

/* How a tier scales CPU behaviour. Multipliers on times and errors: a harder
 * tier has smaller delay multipliers and smaller error. afl is the identity -
 * today's numbers - so the default tier never moves. */
typedef struct GaaDifficultyTuning {
    float reaction;       /* CPU reaction time (higher = reacts later) */
    float tackle_commit;  /* tackle commit delay */
    float error;          /* pass/shot error */
    float pressing;       /* pressing budget (higher = presses harder) */
    float stamina_drain;  /* CPU stamina drain (higher = tires sooner) */
} GaaDifficultyTuning;

void gaa_match_settings_default(GaaMatchSettings *s);
const GaaDifficultyTuning *gaa_difficulty_tuning(GaaDifficulty d);
const char *gaa_difficulty_name(GaaDifficulty d);      /* "rookie"/"club"/"afl" */
const char *gaa_assist_profile_name(GaaAssistProfile a); /* "Arcade"/"Standard"/"Simulation" */

/* One-line human summary for pause screens and saved match summaries, e.g.
 * "rookie - Arcade - 35 min/half - Wind on - Ref normal - Cam 0". Returns the
 * length written (like snprintf). Both games render this same string. */
int gaa_match_settings_summary(const GaaMatchSettings *s, char *buf, size_t cap);

/* FNV-1a over the canonical serialization: equal settings, equal hash. */
unsigned int gaa_match_settings_hash(const GaaMatchSettings *s);

/* Standalone text form (key=value, versioned). Loading starts from defaults
 * and overlays recognized keys, so older or partial blobs migrate. */
int gaa_match_settings_save_text(const GaaMatchSettings *s, char *buf, size_t cap);
int gaa_match_settings_load_text(GaaMatchSettings *s, const char *text);

#ifdef __cplusplus
}
#endif

#endif /* GAA_MATCH_SETTINGS_H */
