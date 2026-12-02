#ifndef GAA_RENDER_TIER_H
#define GAA_RENDER_TIER_H

#include <stddef.h>

typedef enum GaaRenderTier {
    GAA_RENDER_TIER_LAPTOP = 0,
    GAA_RENDER_TIER_BROADCAST = 1,
    GAA_RENDER_TIER_COUNT = 2
} GaaRenderTier;

typedef struct GaaRenderConfig {
    GaaRenderTier tier;
    const char *name;
    const char *short_name;
    float render_scale;
    int hdr_fbo;
    int agx_tonemap;
    int fxaa;
    float sharpen;
    int bloom;
    int shadow_mode;
    int dynamic_player_shadows;
    int crowd_stride;
    int msaa_hint;
    int specular_wrap;
    float pose_far_dist;
    float pose_lod_reuse_dist;
    float hair_cull_dist;
    float planar_shadow_dist;
    int player_shadow_res;
    float player_shadow_span;
    int ssao;
    int pbr_detail;
    float lod1_dist;
    float lod2_dist;
} GaaRenderConfig;

static inline GaaRenderConfig gaa_render_config_for_tier(GaaRenderTier tier)
{
    if (tier == GAA_RENDER_TIER_BROADCAST) {
        GaaRenderConfig cfg = {
            GAA_RENDER_TIER_BROADCAST,
            "Broadcast (Ultra)",
            "Broadcast",
            1.0f,
            1,      /* hdr_fbo */
            1,      /* agx_tonemap */
            1,      /* fxaa */
            0.08f,  /* sharpen */
            1,      /* bloom */
            2,      /* shadow_mode: 3x3 soft PCF */
            1,      /* dynamic_player_shadows */
            1,      /* crowd_stride: full crowd */
            1,      /* msaa_hint */
            1,      /* specular_wrap: full PBR-style rim + turf sheen */
            40.0f,  /* pose_far_dist */
            58.0f,  /* pose_lod_reuse_dist */
            48.0f,  /* hair_cull_dist */
            48.0f,  /* planar_shadow_dist */
            4096,   /* player_shadow_res: 4K dynamic player + ball shadows */
            96.0f,  /* player_shadow_span: tight camera-frustum dynamic shadow span */
            1,      /* ssao: contact grounding AO */
            1,      /* pbr_detail: SSS skin, clearcoat eyes, anisotropic hair, rain/grass */
            42.0f,  /* lod1_dist */
            68.0f   /* lod2_dist */
        };
        return cfg;
    }
    {
        GaaRenderConfig cfg = {
            GAA_RENDER_TIER_LAPTOP,
            "Laptop (iGPU)",
            "Laptop",
            0.85f,
            0,      /* hdr_fbo: fast RGBA8 */
            1,      /* agx_tonemap: near-zero cost, broadcast grade */
            1,      /* fxaa */
            0.42f,  /* sharpen: crisp 0.85x upscale */
            0,      /* bloom */
            1,      /* shadow_mode: 1-tap shadow map */
            0,      /* dynamic_player_shadows: fast contact shadows */
            2,      /* crowd_stride: 50% crowd density */
            0,      /* msaa_hint */
            0,      /* specular_wrap */
            22.0f,  /* pose_far_dist */
            34.0f,  /* pose_lod_reuse_dist */
            24.0f,  /* hair_cull_dist */
            24.0f,  /* planar_shadow_dist */
            0,      /* player_shadow_res: <= 1 shadow pass per frame */
            0.0f,   /* player_shadow_span */
            0,      /* ssao */
            0,      /* pbr_detail: normal + AO + cheap skin wrap */
            20.0f,  /* lod1_dist */
            36.0f   /* lod2_dist */
        };
        return cfg;
    }
}

static inline int gaa_render_lod_for_dist(const GaaRenderConfig *cfg, float dist, int force_lod0)
{
    if (force_lod0 || !cfg) return 0;
    if (dist > cfg->lod2_dist) return 2;
    if (dist > cfg->lod1_dist) return 1;
    return 0;
}

static inline const char *gaa_render_tier_id(GaaRenderTier tier)
{
    return tier == GAA_RENDER_TIER_BROADCAST ? "broadcast" : "laptop";
}

static inline GaaRenderTier gaa_render_tier_from_quality(int legacy_quality)
{
    return legacy_quality >= 2 ? GAA_RENDER_TIER_BROADCAST : GAA_RENDER_TIER_LAPTOP;
}

static inline int gaa_render_quality_for_tier(GaaRenderTier tier)
{
    return tier == GAA_RENDER_TIER_BROADCAST ? 2 : 1;
}

static inline int gaa_ci_contains(const char *haystack, const char *needle)
{
    if (!haystack || !needle || !*needle) return 0;
    for (const char *h = haystack; *h; h++) {
        const char *a = h, *b = needle;
        while (*a && *b) {
            char ca = *a >= 'A' && *a <= 'Z' ? (char)(*a + ('a' - 'A')) : *a;
            char cb = *b >= 'A' && *b <= 'Z' ? (char)(*b + ('a' - 'A')) : *b;
            if (ca != cb) break;
            a++;
            b++;
        }
        if (!*b) return 1;
    }
    return 0;
}

static inline int gaa_ci_equals(const char *a, const char *b)
{
    if (!a || !b) return 0;
    while (*a && *b) {
        char ca = *a >= 'A' && *a <= 'Z' ? (char)(*a + ('a' - 'A')) : *a;
        char cb = *b >= 'A' && *b <= 'Z' ? (char)(*b + ('a' - 'A')) : *b;
        if (ca != cb) return 0;
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

static inline int gaa_render_tier_parse(const char *str, GaaRenderTier *out)
{
    if (!str || !out) return 0;
    if (gaa_ci_equals(str, "laptop") || gaa_ci_equals(str, "igpu") ||
        gaa_ci_equals(str, "low") || gaa_ci_equals(str, "0")) {
        *out = GAA_RENDER_TIER_LAPTOP;
        return 1;
    }
    if (gaa_ci_equals(str, "broadcast") || gaa_ci_equals(str, "ultra") ||
        gaa_ci_equals(str, "high") || gaa_ci_equals(str, "1")) {
        *out = GAA_RENDER_TIER_BROADCAST;
        return 1;
    }
    return 0;
}

/* Returns 1 when GL_RENDERER indicates an integrated/software GPU that should
 * default to Laptop (iGPU) mode, or 0 for dedicated GPUs. */
static inline int gaa_render_detect_laptop_gpu(const char *gl_renderer)
{
    if (!gl_renderer || !*gl_renderer) return 1;
    if (gaa_ci_contains(gl_renderer, "nvidia") ||
        gaa_ci_contains(gl_renderer, "geforce") ||
        gaa_ci_contains(gl_renderer, "rtx") ||
        gaa_ci_contains(gl_renderer, "gtx") ||
        gaa_ci_contains(gl_renderer, "quadro") ||
        gaa_ci_contains(gl_renderer, "radeon rx") ||
        gaa_ci_contains(gl_renderer, "radeon pro") ||
        gaa_ci_contains(gl_renderer, "arc a") ||
        gaa_ci_contains(gl_renderer, "arc b") ||
        gaa_ci_contains(gl_renderer, "arc(tm) a") ||
        gaa_ci_contains(gl_renderer, "arc(tm) b")) {
        return 0;
    }
    if (gaa_ci_contains(gl_renderer, "intel") ||
        gaa_ci_contains(gl_renderer, "uhd") ||
        gaa_ci_contains(gl_renderer, "iris") ||
        gaa_ci_contains(gl_renderer, "hd graphics") ||
        gaa_ci_contains(gl_renderer, "vega") ||
        gaa_ci_contains(gl_renderer, "radeon graphics") ||
        gaa_ci_contains(gl_renderer, "llvmpipe") ||
        gaa_ci_contains(gl_renderer, "swiftshader") ||
        gaa_ci_contains(gl_renderer, "softpipe") ||
        gaa_ci_contains(gl_renderer, "apple m1") ||
        gaa_ci_contains(gl_renderer, "apple m2") ||
        gaa_ci_contains(gl_renderer, "gdi generic") ||
        gaa_ci_contains(gl_renderer, "mesa")) {
        return 1;
    }
    return 1;
}

static inline int gaa_render_should_fallback_fps(int auto_mode, GaaRenderTier current, double avg_frame_ms)
{
    return auto_mode && current == GAA_RENDER_TIER_BROADCAST && avg_frame_ms > 24.0;
}

typedef enum GaaWeatherMode {
    GAA_WEATHER_DAY = 0,
    GAA_WEATHER_DUSK = 1,
    GAA_WEATHER_FLOODLIGHT = 2,
    GAA_WEATHER_RAIN = 3,
    GAA_WEATHER_OVERCAST = 4,
    GAA_WEATHER_COUNT = 5
} GaaWeatherMode;

typedef struct GaaWeatherConfig {
    GaaWeatherMode mode;
    const char *id;
    const char *name;
    float sun_dir[3];
    float sun_color[3];
    float sky_color[3];
    float ground_color[3];
    float haze_color[3];
    unsigned char clear_rgb[3];
    unsigned char sky_tint[3];
    float wetness;
    float rain_intensity;
    int floodlights;
} GaaWeatherConfig;

static inline GaaWeatherConfig gaa_weather_config_for_mode(GaaWeatherMode mode)
{
    switch (mode) {
    case GAA_WEATHER_DUSK: {
        GaaWeatherConfig w = {
            GAA_WEATHER_DUSK, "dusk", "Dusk",
            { -0.62f, -0.36f, -0.69f },
            { 1.15f, 0.72f, 0.44f },
            { 0.46f, 0.42f, 0.58f },
            { 0.24f, 0.22f, 0.20f },
            { 0.72f, 0.56f, 0.54f },
            { 158, 134, 152 },
            { 238, 178, 148 },
            0.12f, 0.0f, 1
        };
        return w;
    }
    case GAA_WEATHER_FLOODLIGHT: {
        GaaWeatherConfig w = {
            GAA_WEATHER_FLOODLIGHT, "night", "Floodlit Night",
            { -0.34f, -0.80f, -0.49f },
            { 0.94f, 0.96f, 1.04f },
            { 0.22f, 0.28f, 0.44f },
            { 0.14f, 0.18f, 0.16f },
            { 0.14f, 0.18f, 0.28f },
            { 24, 34, 58 },
            { 44, 58, 96 },
            0.32f, 0.0f, 1
        };
        return w;
    }
    case GAA_WEATHER_RAIN: {
        GaaWeatherConfig w = {
            GAA_WEATHER_RAIN, "rain", "Rain",
            { -0.38f, -0.76f, -0.52f },
            { 0.62f, 0.66f, 0.72f },
            { 0.40f, 0.45f, 0.52f },
            { 0.22f, 0.25f, 0.22f },
            { 0.52f, 0.56f, 0.60f },
            { 122, 134, 146 },
            { 148, 160, 174 },
            0.85f, 1.0f, 1
        };
        return w;
    }
    case GAA_WEATHER_OVERCAST: {
        GaaWeatherConfig w = {
            GAA_WEATHER_OVERCAST, "overcast", "Overcast",
            { -0.32f, -0.82f, -0.47f },
            { 0.76f, 0.79f, 0.84f },
            { 0.54f, 0.58f, 0.64f },
            { 0.27f, 0.30f, 0.26f },
            { 0.64f, 0.68f, 0.72f },
            { 158, 168, 178 },
            { 196, 206, 216 },
            0.18f, 0.0f, 0
        };
        return w;
    }
    case GAA_WEATHER_DAY:
    default: {
        GaaWeatherConfig w = {
            GAA_WEATHER_DAY, "day", "Day",
            { -0.42f, -0.74f, -0.52f },
            { 0.98f, 0.93f, 0.82f },
            { 0.50f, 0.56f, 0.66f },
            { 0.30f, 0.32f, 0.26f },
            { 0.70f, 0.78f, 0.86f },
            { 150, 185, 220 },
            { 255, 255, 255 },
            0.0f, 0.0f, 0
        };
        return w;
    }
    }
}

static inline const char *gaa_weather_id(GaaWeatherMode mode)
{
    return gaa_weather_config_for_mode(mode).id;
}

static inline int gaa_weather_parse(const char *str, GaaWeatherMode *out)
{
    if (!str || !out) return 0;
    if (gaa_ci_equals(str, "day") || gaa_ci_equals(str, "0")) { *out = GAA_WEATHER_DAY; return 1; }
    if (gaa_ci_equals(str, "dusk") || gaa_ci_equals(str, "sunset") || gaa_ci_equals(str, "1")) { *out = GAA_WEATHER_DUSK; return 1; }
    if (gaa_ci_equals(str, "night") || gaa_ci_equals(str, "floodlight") || gaa_ci_equals(str, "floodlit") || gaa_ci_equals(str, "2")) { *out = GAA_WEATHER_FLOODLIGHT; return 1; }
    if (gaa_ci_equals(str, "rain") || gaa_ci_equals(str, "wet") || gaa_ci_equals(str, "3")) { *out = GAA_WEATHER_RAIN; return 1; }
    if (gaa_ci_equals(str, "overcast") || gaa_ci_equals(str, "cloudy") || gaa_ci_equals(str, "4")) { *out = GAA_WEATHER_OVERCAST; return 1; }
    return 0;
}

#endif
