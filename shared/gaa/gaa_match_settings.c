#include "gaa_match_settings.h"

#include <stdio.h>
#include <string.h>

/* The default tier is the identity: today's behaviour, not tuned here (#825
 * non-goals). Rookie and club scale the CPU down so the tiers are learnable;
 * the tier test on the issue measures the margin. */
static const GaaDifficultyTuning kTuning[GAA_DIFFICULTY_COUNT] = {
    /* rookie */ { 1.35f, 1.40f, 1.50f, 0.55f, 1.15f },
    /* club   */ { 1.15f, 1.20f, 1.25f, 0.80f, 1.05f },
    /* afl    */ { 1.00f, 1.00f, 1.00f, 1.00f, 1.00f },
};

static const char *kDifficultyName[GAA_DIFFICULTY_COUNT] = {
    "rookie", "club", "afl",
};

static const char *kAssistName[GAA_ASSISTS_COUNT] = {
    "Arcade", "Standard", "Simulation",
};

void gaa_match_settings_default(GaaMatchSettings *s)
{
    if (!s) return;
    s->version = GAA_MATCH_SETTINGS_VERSION;
    s->seed = 1u;
    s->difficulty = GAA_DIFFICULTY_AFL;
    s->assists = GAA_ASSISTS_STANDARD;
    s->match_minutes = 35;
    s->wind = 1;
    s->referee_strictness = 1;
    s->camera_preset = 0;
    s->hook_block_assist = 0;
}

const GaaDifficultyTuning *gaa_difficulty_tuning(GaaDifficulty d)
{
    if (d < 0 || d >= GAA_DIFFICULTY_COUNT) d = GAA_DIFFICULTY_AFL;
    return &kTuning[d];
}

const char *gaa_difficulty_name(GaaDifficulty d)
{
    if (d < 0 || d >= GAA_DIFFICULTY_COUNT) return "afl";
    return kDifficultyName[d];
}

const char *gaa_assist_profile_name(GaaAssistProfile a)
{
    if (a < 0 || a >= GAA_ASSISTS_COUNT) return "Standard";
    return kAssistName[a];
}

int gaa_match_settings_summary(const GaaMatchSettings *s, char *buf, size_t cap)
{
    static const char *kRefName[3] = { "lenient", "normal", "strict" };
    const char *ref;
    int n;
    if (!s || !buf || cap == 0) return 0;
    ref = (s->referee_strictness >= 0 && s->referee_strictness <= 2)
              ? kRefName[s->referee_strictness] : "normal";
    n = snprintf(buf, cap, "%s - %s - %d min/half - Wind %s - Ref %s - Cam %d%s",
                 gaa_difficulty_name(s->difficulty), gaa_assist_profile_name(s->assists),
                 s->match_minutes, s->wind ? "on" : "off", ref,
                 s->camera_preset, s->hook_block_assist ? " - Hook/block on" : "");
    return n < 0 ? 0 : (size_t)n >= cap ? (int)cap - 1 : n;
}

int gaa_match_settings_save_text(const GaaMatchSettings *s, char *buf, size_t cap)
{
    size_t pos = 0;
    if (!s || !buf || cap == 0) return 0;
    #define EMIT(...) do { \
        int n = snprintf(buf + pos, cap - pos, __VA_ARGS__); \
        if (n < 0 || pos + (size_t)n >= cap) return 0; \
        pos += (size_t)n; \
    } while (0)

    EMIT("gaa_match_settings_v1=1\n");
    EMIT("settings_version=%d\nseed=%u\n", s->version, s->seed);
    EMIT("difficulty=%d\nassists=%d\n", (int)s->difficulty, (int)s->assists);
    EMIT("match_minutes=%d\nwind=%d\nreferee_strictness=%d\n",
         s->match_minutes, s->wind, s->referee_strictness);
    EMIT("camera_preset=%d\nhook_block_assist=%d\n",
         s->camera_preset, s->hook_block_assist);
    #undef EMIT
    return 1;
}

int gaa_match_settings_load_text(GaaMatchSettings *s, const char *text)
{
    if (!s || !text || !strstr(text, "gaa_match_settings_v1=1")) return 0;
    GaaMatchSettings tmp;
    gaa_match_settings_default(&tmp);
    const char *p = text;
    char line[128];
    while (*p) {
        size_t len = 0;
        while (p[len] && p[len] != '\n' && p[len] != '\r' && len < sizeof line - 1) len++;
        memcpy(line, p, len);
        line[len] = '\0';
        p += len;
        while (*p == '\n' || *p == '\r') p++;

        int a;
        unsigned int u;
        if (sscanf(line, "settings_version=%d", &a) == 1) tmp.version = a;
        else if (sscanf(line, "seed=%u", &u) == 1) tmp.seed = u;
        else if (sscanf(line, "difficulty=%d", &a) == 1) {
            if (a >= 0 && a < GAA_DIFFICULTY_COUNT) tmp.difficulty = (GaaDifficulty)a;
        } else if (sscanf(line, "assists=%d", &a) == 1) {
            if (a >= 0 && a < GAA_ASSISTS_COUNT) tmp.assists = (GaaAssistProfile)a;
        } else if (sscanf(line, "match_minutes=%d", &a) == 1) tmp.match_minutes = a;
        else if (sscanf(line, "wind=%d", &a) == 1) tmp.wind = a ? 1 : 0;
        else if (sscanf(line, "referee_strictness=%d", &a) == 1) tmp.referee_strictness = a;
        else if (sscanf(line, "camera_preset=%d", &a) == 1) tmp.camera_preset = a;
        else if (sscanf(line, "hook_block_assist=%d", &a) == 1) tmp.hook_block_assist = a ? 1 : 0;
    }
    *s = tmp;
    return 1;
}

unsigned int gaa_match_settings_hash(const GaaMatchSettings *s)
{
    char buf[512];
    unsigned int h = 2166136261u;
    if (!s) return 0u;
    if (!gaa_match_settings_save_text(s, buf, sizeof buf)) return 0u;
    for (const unsigned char *p = (const unsigned char *)buf; *p; p++) {
        h ^= *p;
        h *= 16777619u;
    }
    return h;
}
