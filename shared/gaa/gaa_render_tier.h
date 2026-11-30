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
            48.0f   /* planar_shadow_dist */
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
            24.0f   /* planar_shadow_dist */
        };
        return cfg;
    }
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

#endif
