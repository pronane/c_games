#include "../gaa_common.h"
#include "../gaa_render_tier.h"
#include "../gaa_presentation.h"
#include "../gaa_season.h"
#include "../gaa_netplay.h"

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

static void test_symmetry_helpers(void)
{
    float x = 0.0f, z = 0.0f;
    gaa_team_formation(0, 1, &x, &z);
    assert(fabsf(x - 18.0f) < 1e-4f && fabsf(z - 17.0f) < 1e-4f);
    gaa_team_formation(1, 1, &x, &z);
    assert(fabsf(x - (GAA_PITCH_LENGTH - 18.0f)) < 1e-4f);
    assert(fabsf(z - (GAA_PITCH_WIDTH - 17.0f)) < 1e-4f);
    assert(gaa_attack_dir(0) == 1.0f && gaa_attack_dir(1) == -1.0f);
    assert(gaa_lateral_offset(0, 1.8f) == 1.8f);
    assert(gaa_lateral_offset(1, 1.8f) == -1.8f);
    /* More space on the low wing wins; a centred tie is attack-left. */
    assert(fabsf(gaa_pick_sideline(9.0f, 12.0f, 3.0f, 73.0f, 42.5f, 0) - 12.0f) < 1e-4f);
    assert(fabsf(gaa_pick_sideline(4.0f, 12.0f, 4.0f, 73.0f, 42.5f, 0) - 73.0f) < 1e-4f);
    assert(fabsf(gaa_pick_sideline(4.0f, 12.0f, 4.0f, 73.0f, 42.5f, 1) - 12.0f) < 1e-4f);
    assert(gaa_open_wing_bias(4.0f, 4.0f, 4.0f) == 0.0f);
    assert(gaa_open_wing_bias(2.0f, 8.0f, 4.0f) == 4.0f);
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
    assert(gaa_weather_parse("overcast", &wm) && wm == GAA_WEATHER_OVERCAST);
    assert(gaa_weather_parse("cloudy", &wm) && wm == GAA_WEATHER_OVERCAST);
    assert(!gaa_weather_parse("snow", &wm));
    assert(gaa_weather_config_for_mode(GAA_WEATHER_DAY).floodlights == 0);
    assert(gaa_weather_config_for_mode(GAA_WEATHER_OVERCAST).floodlights == 0);
    assert(gaa_weather_config_for_mode(GAA_WEATHER_OVERCAST).wetness > 0.1f &&
           gaa_weather_config_for_mode(GAA_WEATHER_OVERCAST).rain_intensity == 0.0f);
    assert(gaa_weather_config_for_mode(GAA_WEATHER_FLOODLIGHT).floodlights == 1);
    assert(gaa_weather_config_for_mode(GAA_WEATHER_FLOODLIGHT).sun_color[0] < 0.45f);
    assert(gaa_weather_config_for_mode(GAA_WEATHER_DUSK).sun_color[0] >
           gaa_weather_config_for_mode(GAA_WEATHER_DUSK).sun_color[2] * 2.0f);
    assert(gaa_weather_config_for_mode(GAA_WEATHER_RAIN).sun_color[0] <
           gaa_weather_config_for_mode(GAA_WEATHER_OVERCAST).sun_color[0]);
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

static void test_season_and_netplay(void)
{
    GaaSeasonState s, loaded;
    int h = -1, a = -1;
    char lbl[64] = { 0 };
    int pg[2][GAA_TEAM_SIZE] = {{0}}, pp[2][GAA_TEAM_SIZE] = {{0}}, pt[2][GAA_TEAM_SIZE] = {{0}};
    char buf[16384];
    GaaLeagueRow table[GAA_TEAM_COUNT];
    GaaScorerStat top[8];

    /* 1. League mode: play 6 rounds + final and verify standings + 2-pointer tallies + save/load. */
    gaa_season_init(&s, 1, 2, 12345u);
    s.active_mode = GAA_SEASON_LEAGUE;
    for (int r = 0; r < GAA_SEASON_LEAGUE_ROUNDS; r++) {
        assert(gaa_season_next_fixture(&s, &h, &a, lbl, sizeof lbl) == 1);
        int user_side = (h == s.user_county) ? 0 : 1;
        memset(pg, 0, sizeof pg); memset(pp, 0, sizeof pp); memset(pt, 0, sizeof pt);
        pg[user_side][13] = 1;
        pp[user_side][10] = 6;
        pt[user_side][10] = 2; /* two 2-pointers */
        gaa_season_record_match(&s, h, a,
                                user_side == 0 ? 1 : 0, user_side == 0 ? 12 : 8, user_side == 0 ? 2 : 0,
                                user_side == 1 ? 1 : 0, user_side == 1 ? 12 : 8, user_side == 1 ? 2 : 0,
                                pg, pp, pt);
    }
    assert(s.league_round == GAA_SEASON_LEAGUE_ROUNDS);
    gaa_season_league_table(&s, table);
    assert(table[0].county == 2);
    assert(table[0].league_points == 12);
    assert(table[0].two_pointers_for == 12);
    assert(gaa_season_next_fixture(&s, &h, &a, lbl, sizeof lbl) == 1);
    assert(strstr(lbl, "Final") != NULL);
    gaa_season_record_match(&s, h, a, h == 2 ? 2 : 0, h == 2 ? 14 : 9, h == 2 ? 1 : 0,
                            a == 2 ? 2 : 0, a == 2 ? 14 : 9, a == 2 ? 1 : 0, pg, pp, pt);
    assert(s.league_champion == 2 && s.league_titles == 1);

    /* 2. Championship bracket progression through All-Ireland Final. */
    s.active_mode = GAA_SEASON_CHAMPIONSHIP;
    for (int step = 0; step < GAA_CHAMP_ROUNDS; step++) {
        if (gaa_season_next_fixture(&s, &h, &a, lbl, sizeof lbl)) {
            int us = (h == s.user_county) ? 0 : 1;
            gaa_season_record_match(&s, h, a, us == 0 ? 2 : 0, us == 0 ? 15 : 10, 0,
                                    us == 1 ? 2 : 0, us == 1 ? 15 : 10, 0, pg, pp, pt);
        } else {
            assert(gaa_season_sim_round(&s) == 1);
        }
    }
    assert(s.champ_round == GAA_CHAMP_ROUNDS);
    assert(s.champ_champion == 2 && s.all_ireland_titles == 1);

    /* 3. Top scorers & save/load round-trip. */
    int nt = gaa_season_top_scorers(&s, top, 8);
    assert(nt >= 2 && top[0].county == 2);
    assert(gaa_season_save_text(&s, buf, sizeof buf) == 1);
    assert(gaa_season_load_text(&loaded, buf) == 1);
    assert(loaded.league_champion == s.league_champion);
    assert(loaded.champ_champion == s.champ_champion);
    assert(loaded.total_two_pointers == s.total_two_pointers);
    assert(loaded.scorers[2 * GAA_TEAM_SIZE + 10].two_pointers == s.scorers[2 * GAA_TEAM_SIZE + 10].two_pointers);

    /* 4. Netplay input packing/unpacking & deterministic hash helper. */
    uint16_t bits = gaa_net_pack_fields(0.8f, -0.8f, 1, 0, 1, 0, 0, 1, 0, 0, 1, 0, 1, 0);
    float mx = 0, mz = 0, pw = 0;
    int sp = 0, hp = 0, kk = 0, kl = 0, kln = 0, so = 0, pk = 0, tk = 0, jk = 0, sw = 0, hf = 0, sx = 0;
    gaa_net_unpack_fields(bits, &mx, &mz, &pw, &sp, &hp, &kk, &kl, &kln, &so, &pk, &tk, &jk, &sw, &hf, &sx);
    assert(mx > 0.6f && mz < -0.6f && sp == 1 && kk == 1 && so == 1 && jk == 1 && hf == 1 && hp == 0 && pw > 0.5f);
    uint32_t h1 = gaa_fnv_f32(gaa_fnv_i32(2166136261u, 42), 12.3456f);
    uint32_t h2 = gaa_fnv_f32(gaa_fnv_i32(2166136261u, 42), 12.34561f);
    assert(h1 == h2);
}

int main(void)
{
    test_carry_steps_and_ring();
    test_symmetry_helpers();
    test_rectangles_zones_and_tackle();
    test_cards_dissent_and_scoring();
    test_render_tiers();
    test_presentation_abi();
    test_season_and_netplay();
    puts("Shared GAA rules tests passed.");
    return 0;
}
