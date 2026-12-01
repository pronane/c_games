#include "../gaa_common.h"
#include "../gaa_render_tier.h"
#include "../gaa_presentation.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static void test_carry_steps_and_ring(void)
{
    int steps = 0;
    float step_t = 0.0f;
    assert(gaa_step_ring(steps, step_t) == GAA_RING_NONE);
    assert(!gaa_count_steps(&steps, &step_t, GAA_STEP_LENGTH * 2.0f, GAA_CARRY_STEPS));
    assert(steps == 2 && gaa_step_ring(steps, step_t) == GAA_RING_NORMAL);
    assert(!gaa_count_steps(&steps, &step_t, GAA_STEP_LENGTH, GAA_CARRY_STEPS));
    assert(steps == 3 && gaa_step_ring(steps, step_t) == GAA_RING_ORANGE);
    assert(!gaa_count_steps(&steps, &step_t, GAA_STEP_LENGTH, GAA_CARRY_STEPS));
    assert(steps == 4 && gaa_step_ring(steps, step_t) == GAA_RING_RED);
    assert(gaa_count_steps(&steps, &step_t, GAA_STEP_LENGTH, GAA_CARRY_STEPS) == 1);
}

static void test_rectangles_zones_and_tackle(void)
{
    assert(gaa_in_large_rectangle(0, 10.0f, GAA_PITCH_WIDTH * 0.5f));
    assert(!gaa_in_large_rectangle(0, 15.0f, GAA_PITCH_WIDTH * 0.5f));
    assert(gaa_in_small_rectangle(1, 137.0f, GAA_PITCH_WIDTH * 0.5f));
    assert(!gaa_in_small_rectangle(1, 134.0f, GAA_PITCH_WIDTH * 0.5f));
    assert(gaa_goal_chance_zone(0, 125.0f, GAA_PITCH_WIDTH * 0.5f));
    assert(!gaa_goal_chance_zone(0, 125.0f, 10.0f));

    assert(gaa_tackle_call(50.0f, 40.0f, 1.0f, 0.0f, 52.0f, 40.5f, -1.0f, 0.0f) == GAA_TACKLE_OK);
    assert(gaa_tackle_call(50.0f, 40.0f, 1.0f, 0.0f, 47.0f, 40.0f, 1.0f, 0.0f) == GAA_TACKLE_BEHIND);
    assert(gaa_tackle_call(50.0f, 40.0f, 1.0f, 0.0f, 49.0f, 41.5f, 1.0f, -0.2f) == GAA_TACKLE_SHOULDER);
}

static void test_cards_dissent_and_scoring(void)
{
    int y = 0, b = 0, off = 0, actual = 0, second = 0;
    float bin = 0.0f;
    gaa_apply_card_state(&y, &b, &off, &bin, GAA_SIN_BIN_SECONDS, GAA_CARD_YELLOW, &actual, &second);
    assert(actual == GAA_CARD_YELLOW && second == 0 && y == 1 && off == 0);
    gaa_apply_card_state(&y, &b, &off, &bin, GAA_SIN_BIN_SECONDS, GAA_CARD_BLACK, &actual, &second);
    assert(actual == GAA_CARD_RED && second == 1 && off == 2);

    assert(fabsf(gaa_dissent_advance_x(0, 100.0f) - (GAA_PITCH_LENGTH - GAA_CLEARANCE_RADIUS)) < 1e-4f);
    assert(fabsf(gaa_dissent_advance_x(1, 40.0f) - GAA_CLEARANCE_RADIUS) < 1e-4f);
    assert(gaa_total_score(2, 14) == 20);
    assert(gaa_team_name(0)[0] == 'N');
    assert(gaa_player_role(0)[0] == 'G');
    assert(gaa_player_role(7)[0] == 'M');
}

static void test_render_tiers(void)
{
    GaaRenderConfig laptop = gaa_render_config_for_tier(GAA_RENDER_TIER_LAPTOP);
    GaaRenderConfig broadcast = gaa_render_config_for_tier(GAA_RENDER_TIER_BROADCAST);
    GaaRenderTier parsed = GAA_RENDER_TIER_LAPTOP;

    assert(laptop.tier == GAA_RENDER_TIER_LAPTOP);
    assert(laptop.render_scale < 1.0f && laptop.agx_tonemap == 1 && laptop.fxaa == 1);
    assert(laptop.bloom == 0 && laptop.crowd_stride == 2 && laptop.dynamic_player_shadows == 0);
    assert(laptop.player_shadow_res == 0 && laptop.ssao == 0 && laptop.pbr_detail == 0);
    assert(gaa_render_lod_for_dist(&laptop, 10.0f, 0) == 0);
    assert(gaa_render_lod_for_dist(&laptop, 25.0f, 0) == 1);
    assert(gaa_render_lod_for_dist(&laptop, 45.0f, 0) == 2);
    assert(gaa_render_lod_for_dist(&laptop, 45.0f, 1) == 0);

    assert(broadcast.tier == GAA_RENDER_TIER_BROADCAST);
    assert(broadcast.render_scale == 1.0f && broadcast.hdr_fbo == 1 && broadcast.bloom == 1);
    assert(broadcast.shadow_mode == 2 && broadcast.crowd_stride == 1 && broadcast.dynamic_player_shadows == 1);
    assert(broadcast.player_shadow_res == 4096 && broadcast.ssao == 1 && broadcast.pbr_detail == 1);
    assert(gaa_render_lod_for_dist(&broadcast, 35.0f, 0) == 0);
    assert(gaa_render_lod_for_dist(&broadcast, 50.0f, 0) == 1);
    assert(gaa_render_lod_for_dist(&broadcast, 75.0f, 0) == 2);

    assert(strcmp(gaa_render_tier_id(GAA_RENDER_TIER_LAPTOP), "laptop") == 0);
    assert(strcmp(gaa_render_tier_id(GAA_RENDER_TIER_BROADCAST), "broadcast") == 0);
    assert(gaa_render_tier_parse("laptop", &parsed) && parsed == GAA_RENDER_TIER_LAPTOP);
    assert(gaa_render_tier_parse("iGPU", &parsed) && parsed == GAA_RENDER_TIER_LAPTOP);
    assert(gaa_render_tier_parse("Broadcast", &parsed) && parsed == GAA_RENDER_TIER_BROADCAST);
    assert(gaa_render_tier_parse("ultra", &parsed) && parsed == GAA_RENDER_TIER_BROADCAST);
    assert(!gaa_render_tier_parse("unknown", &parsed));

    assert(gaa_render_detect_laptop_gpu("Intel(R) Iris(R) Xe Graphics") == 1);
    assert(gaa_render_detect_laptop_gpu("Intel(R) Arc(TM) Graphics") == 1);
    assert(gaa_render_detect_laptop_gpu("AMD Radeon(TM) Graphics") == 1);
    assert(gaa_render_detect_laptop_gpu("llvmpipe (LLVM 15.0.7, 256 bits)") == 1);
    assert(gaa_render_detect_laptop_gpu("NVIDIA GeForce RTX 4070 Laptop GPU") == 0);
    assert(gaa_render_detect_laptop_gpu("AMD Radeon RX 7800 XT") == 0);
    assert(gaa_render_detect_laptop_gpu("Intel(R) Arc(TM) A770 Graphics") == 0);

    assert(gaa_render_should_fallback_fps(1, GAA_RENDER_TIER_BROADCAST, 28.0) == 1);
    assert(gaa_render_should_fallback_fps(0, GAA_RENDER_TIER_BROADCAST, 28.0) == 0);
    assert(gaa_render_should_fallback_fps(1, GAA_RENDER_TIER_LAPTOP, 28.0) == 0);
    assert(gaa_render_should_fallback_fps(1, GAA_RENDER_TIER_BROADCAST, 16.5) == 0);

    GaaWeatherMode wm = GAA_WEATHER_DAY;
    assert(gaa_weather_parse("day", &wm) && wm == GAA_WEATHER_DAY);
    assert(gaa_weather_parse("Dusk", &wm) && wm == GAA_WEATHER_DUSK);
    assert(gaa_weather_parse("floodlit", &wm) && wm == GAA_WEATHER_FLOODLIGHT);
    assert(gaa_weather_parse("rain", &wm) && wm == GAA_WEATHER_RAIN);
    assert(!gaa_weather_parse("snow", &wm));
    assert(gaa_weather_config_for_mode(GAA_WEATHER_DAY).floodlights == 0);
    assert(gaa_weather_config_for_mode(GAA_WEATHER_FLOODLIGHT).floodlights == 1);
    assert(gaa_weather_config_for_mode(GAA_WEATHER_RAIN).rain_intensity > 0.5f);
    assert(gaa_weather_config_for_mode(GAA_WEATHER_RAIN).wetness > 0.8f);
}

static int mock_render_frame(void *ctx, const GaaRenderSnapshot *snap, const GaaRenderConfig *cfg)
{
    int *calls = (int *)ctx;
    if (!snap || !cfg) return 0;
    (*calls)++;
    return snap->sport == GAA_SPORT_HURLING ? 11 : 22;
}

static void test_presentation_abi(void)
{
    GaaRenderConfig cfg = gaa_render_config_for_tier(GAA_RENDER_TIER_BROADCAST);
    GaaRenderSnapshot snap;
    int calls = 0;
    GaaPresentationBackend backend = {
        GAA_PRESENTATION_ABI_VERSION,
        "mock-nextgen",
        &calls,
        mock_render_frame
    };

    gaa_render_snapshot_init(&snap, GAA_SPORT_HURLING, 1.5f, GAA_WEATHER_FLOODLIGHT, &cfg);
    assert(snap.abi_version == GAA_PRESENTATION_ABI_VERSION);
    assert(snap.struct_size == sizeof(GaaRenderSnapshot));
    assert(snap.alpha == 1.0f);
    assert(snap.weather == GAA_WEATHER_FLOODLIGHT);
    assert(snap.tier == GAA_RENDER_TIER_BROADCAST);
    assert(gaa_render_snapshot_valid(&snap) == 1);
    assert(gaa_presentation_submit(&backend, &snap, &cfg) == 11);
    assert(calls == 1);

    snap.abi_version = 999u;
    assert(gaa_render_snapshot_valid(&snap) == 0);
    assert(gaa_presentation_submit(&backend, &snap, &cfg) == 0);
    assert(calls == 1);
}

int main(void)
{
    test_carry_steps_and_ring();
    test_rectangles_zones_and_tackle();
    test_cards_dissent_and_scoring();
    test_render_tiers();
    test_presentation_abi();
    puts("Shared GAA rules tests passed.");
    return 0;
}
