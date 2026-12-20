#include "../gaa_common.h"
#include "../gaa_kernel.h"
#include "sports_sim_adapter.h"
#include "../gaa_render_tier.h"
#include "../gaa_presentation.h"
#include "../gaa_season.h"
#include "../gaa_match_settings.h"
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

static void test_season_save_rejects_incomplete_or_invalid_state(void)
{
    GaaSeasonState original, loaded;
    char valid[16384], damaged[16384];
    char *field;

    gaa_season_init(&original, 0, 2, 77u);
    assert(gaa_season_save_text(&original, valid, sizeof valid));
    gaa_season_init(&loaded, 1, 3, 99u);
    loaded.matches_played = 42;

    strcpy(damaged, valid);
    memcpy(damaged, "gaa_season_v2=1", 15);
    assert(!gaa_season_load_text(&loaded, damaged));
    assert(loaded.sport == 1 && loaded.user_county == 3 && loaded.matches_played == 42);
    assert(!gaa_season_load_text(&loaded, "gaa"));
    assert(loaded.sport == 1 && loaded.user_county == 3 && loaded.matches_played == 42);

    strcpy(damaged, valid);
    field = strstr(damaged, "sport=0");
    assert(field != NULL);
    field[6] = '9';
    assert(!gaa_season_load_text(&loaded, damaged));
    assert(loaded.sport == 1 && loaded.user_county == 3 && loaded.matches_played == 42);

    strcpy(damaged, valid);
    field = strstr(damaged, "career=");
    assert(field != NULL);
    memmove(field, strchr(field, '\n') + 1, strlen(strchr(field, '\n') + 1) + 1);
    assert(!gaa_season_load_text(&loaded, damaged));
    assert(loaded.sport == 1 && loaded.user_county == 3 && loaded.matches_played == 42);

    valid[strlen(valid) - 40] = '\0';
    assert(!gaa_season_load_text(&loaded, valid));
    assert(loaded.sport == 1 && loaded.user_county == 3 && loaded.matches_played == 42);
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

static void count_tick(void *game, const void *home, const void *away, float dt)
{
    int *n = (int *)game;
    (void)home;
    (void)away;
    (void)dt;
    (*n)++;
}

static void test_kernel_profile(const GaaSportProfile *profile)
{
    float x, z, lx, lz, ox, oz, fx, fz;
    unsigned int rng = 1u;
    unsigned int expect_rng = 1u * 1664525u + 1013904223u;
    float expect = (float)((expect_rng >> 8) & 0xFFFFu) / 65535.0f;
    GaaAdvantageView adv;
    GaaAdvantageTick atick;
    GaaFoulDecision foul;
    GaaOfficialPose pose;
    GaaBenchStep bench;
    GaaSubPatch sub;
    GaaPossessionTick poss;
    GaaShootoutTick so;
    float stam[4] = { 1.0f, 0.9f, 0.2f, 0.1f };
    int off[4] = { 0, 0, 0, 0 };
    int ticks = 0, dropped = 0, last = 0;
    float dropped_s = 0.0f, acc = 0.0f;
    float half_s, et_s;
    int minute;
    const GaaSportProfile *other = profile->sport == GAA_KERNEL_SPORT_GAELIC
        ? gaa_profile_hurling() : gaa_profile_gaelic();

    assert(profile->sport == GAA_KERNEL_SPORT_GAELIC || profile->sport == GAA_KERNEL_SPORT_HURLING);
    assert(profile->penalty_distance != other->penalty_distance);
    assert(profile->ball_rest != other->ball_rest);
    assert(gaa_clampf(2.0f, 0.0f, 1.0f) == 1.0f);
    assert(gaa_clampf(-1.0f, 0.0f, 1.0f) == 0.0f);
    assert(fabsf(gaa_distance_squared(0.0f, 0.0f, 3.0f, 4.0f) - 25.0f) < 1e-5f);
    assert(fabsf(gaa_segment_closest_fraction(0.0f, 0.0f, 10.0f, 0.0f, 5.0f, 5.0f) - 0.5f) < 1e-5f);
    assert(gaa_segment_closest_fraction(0.0f, 0.0f, 10.0f, 0.0f, -4.0f, 0.0f) == 0.0f);
    assert(gaa_segment_closest_fraction(1.0f, 1.0f, 1.0f, 1.0f, 4.0f, 4.0f) == 0.0f);
    assert(fabsf(gaa_distance_to_goal(profile, 0, profile->pitch_length, profile->pitch_width * 0.5f)) < 1e-4f);

    assert(gaa_lcg01(&rng) == expect && rng == expect_rng);

    gaa_kickout_spot(profile, 0, 1, &x, &z);
    assert(fabsf(x - (profile->restart_line + profile->kickout_short_m)) < 1e-4f);
    assert(fabsf(z - profile->kickout_short_z) < 1e-4f);
    gaa_kickout_spot(profile, 1, 3, &x, &z);
    assert(fabsf(x - (profile->pitch_length - profile->restart_line - profile->kickout_wing_m)) < 1e-4f);
    assert(fabsf(z - profile->kickout_wing_z) < 1e-4f);
    gaa_kickout_origin(profile, 0, &x, &z);
    assert(fabsf(x - profile->restart_line) < 1e-4f && fabsf(z - profile->pitch_width * 0.5f) < 1e-4f);

    assert(fabsf(gaa_penalty_spot_x(profile, 0) - (profile->pitch_length - profile->penalty_distance)) < 1e-4f);
    assert(fabsf(gaa_penalty_spot_x(profile, 1) - profile->penalty_distance) < 1e-4f);

    assert(gaa_clearance_push(profile, 40.0f, 20.0f, 40.0f, 20.0f, 13.0f, &ox, &oz) == 1);
    assert(fabsf(ox - 54.0f) < 1e-4f && fabsf(oz - 20.0f) < 1e-4f);
    assert(gaa_clearance_push(profile, 40.0f, 20.0f, 80.0f, 20.0f, 13.0f, &ox, &oz) == 0);

    gaa_penalty_keeper_pose(profile, 0, profile->pitch_length, 1, 0.0f, 2, &x, &z, &fx, &fz);
    if (profile->keeper_rush_max > 0.0f) {
        assert(fabsf(x - (profile->pitch_length - profile->keeper_rush_max)) < 1e-4f);
        assert(fabsf(z - (profile->pitch_width * 0.5f + 2.0f * profile->keeper_guess_scale)) < 1e-4f);
    } else {
        assert(fabsf(x - profile->pitch_length) < 1e-4f);
        assert(fabsf(z - profile->pitch_width * 0.5f) < 1e-4f);
    }
    assert(fx == -1.0f && fz == 0.0f);
    assert(fabsf(gaa_penalty_hold_line_x(0, profile->pitch_length, profile->penalty_hold_depth) -
                 (profile->pitch_length - profile->penalty_hold_depth)) < 1e-4f);

    gaa_ball_landing(profile, 10.0f, 12.0f, profile->ball_rest, 0.0f, 0.0f, 0.0f, &lx, &lz);
    assert(fabsf(lx - 10.0f) < 1e-4f && fabsf(lz - 12.0f) < 1e-4f);

    gaa_goalside_point(100.0f, 40.0f, profile->pitch_length, profile->pitch_width * 0.5f, 1.8f, &x, &z);
    assert(x > 100.0f);

    adv.team = 0; adv.time = 2.0f; adv.x = 50.0f; adv.z = 40.0f;
    gaa_advantage_tick(profile, &adv, 0, 0, 1, 58.0f, 0.016f, &atick);
    assert(atick.result == GAA_ADV_CLEARED && atick.team == -1);
    gaa_advantage_tick(profile, &adv, 1, 0, 1, 50.0f, 0.016f, &atick);
    assert(atick.result == GAA_ADV_CLEARED);
    adv.time = 0.01f;
    gaa_advantage_tick(profile, &adv, 0, 1, 0, 0.0f, 0.02f, &atick);
    assert(atick.result == GAA_ADV_CALLBACK && atick.callback_team == 0);
    assert(fabsf(atick.callback_x - 50.0f) < 1e-4f);
    adv.team = -1;
    gaa_advantage_tick(profile, &adv, 0, 0, 0, 0.0f, 0.016f, &atick);
    assert(atick.result == GAA_ADV_IDLE);

    gaa_decide_foul(profile, 0, 0, GAA_MATCH_FOUL_PULL_DOWN, 1, 1, 70.0f, 40.0f,
                    0, -1, -1, 0, &foul);
    assert(foul.foul == GAA_MATCH_FOUL_TECHNICAL && foul.card == GAA_CARD_NONE && !foul.penalty);
    gaa_decide_foul(profile, 1, 4, GAA_MATCH_FOUL_TECHNICAL, 3, 0, 70.0f, 40.0f,
                    0, -1, -1, 0, &foul);
    assert(foul.card == GAA_CARD_YELLOW && !foul.play_advantage);
    gaa_decide_foul(profile, 1, 6, GAA_MATCH_FOUL_PULL_DOWN, 1, 0, 125.0f, profile->pitch_width * 0.5f,
                    0, 0, -1, 0, &foul);
    assert(foul.card == GAA_CARD_BLACK && foul.penalty == 1);
    gaa_decide_foul(profile, 0, 5, GAA_MATCH_FOUL_TECHNICAL, 1, 1, 5.0f, profile->pitch_width * 0.5f,
                    1, 1, -1, 0, &foul);
    assert(foul.penalty == 1 && foul.play_advantage == 0);
    gaa_decide_foul(profile, 0, 5, GAA_MATCH_FOUL_TECHNICAL, 1, 1, 70.0f, 40.0f,
                    1, 1, -1, 0, &foul);
    assert(foul.play_advantage == 1 && fabsf(foul.spot_x - 70.0f) < 1e-4f);
    assert(gaa_cynical_foul(0.5f) == GAA_MATCH_FOUL_TECHNICAL);
    assert(gaa_cynical_foul(0.85f) == GAA_MATCH_FOUL_PULL_DOWN);
    assert(gaa_cynical_foul(0.95f) == GAA_MATCH_FOUL_TRIP);

    assert(gaa_card_notice(GAA_CARD_YELLOW, 1, 0) == GAA_NOTICE_SECOND);
    assert(gaa_card_notice(GAA_CARD_YELLOW, 0, 0) == GAA_NOTICE_YELLOW);
    assert(gaa_card_notice(GAA_CARD_BLACK, 0, 0) == GAA_NOTICE_BLACK);
    assert(gaa_card_notice(GAA_CARD_BLACK, 0, 1) == GAA_NOTICE_BLACK_PENALTY);
    assert(gaa_card_notice(GAA_CARD_RED, 0, 0) == GAA_NOTICE_RED);
    ox = 20.0f; oz = 0.0f;
    gaa_pull_official(&ox, &oz, 0.0f, 0.0f, 9.0f);
    assert(fabsf(ox - 9.0f) < 1e-4f && fabsf(oz) < 1e-4f);

    pose.x = 0.0f; pose.z = 0.0f; pose.facing_x = 1.0f; pose.facing_z = 0.0f;
    pose.movement = 0.0f; pose.signal_time = 0.0f;
    assert(gaa_referee_step(profile, &pose, 80.0f, 40.0f, 2.0f, 1, 10.0f, 0.0f, 0, 0.1f) == GAA_REF_SHOW_CARD);
    assert(pose.x > 0.0f && pose.signal_time == 2.0f);

    gaa_bench_step(profile, 0, 3, 1, 70.0f, 40.0f, 0.01f, 0.05f, 0, 0, &bench);
    assert(bench.returned == 1);
    assert(fabsf(bench.x - (profile->pitch_length * 0.5f - 3.0f)) < 1e-4f);
    assert(fabsf(bench.z - 1.0f) < 1e-4f);
    gaa_bench_step(profile, 1, 2, 2, profile->pitch_length * 0.5f, 40.0f, 0.0f, 0.5f, 0, 0, &bench);
    assert(bench.returned == 0 && bench.hold_for_card == 0);

    assert(gaa_plan_substitution(profile, 0, 0, 0, 0, 0, GAA_SUB_NORMAL, &sub) == 1);
    assert(sub.outcome == GAA_SUB_MADE && sub.subs_used == 1 && sub.set_stamina && sub.clear_action);
    assert(gaa_plan_substitution(profile, 0, 0, profile->max_subs, 0, 0, GAA_SUB_NORMAL, &sub) == 0);
    assert(gaa_plan_substitution(profile, 0, 0, 0, 0, 0, GAA_SUB_BLOOD, &sub) == 1);
    assert(sub.outcome == GAA_SUB_BLOOD_ON && sub.event_blood && sub.blood_subs_used == 1);
    assert(gaa_plan_substitution(profile, 0, 0, 0, 1, 1, GAA_SUB_BLOOD, &sub) == 1);
    assert(sub.outcome == GAA_SUB_BLOOD_RETURN && !sub.set_stamina);
    assert(gaa_plan_substitution(profile, 0, 1, 0, 0, 0, GAA_SUB_BLACK_CARD, &sub) == 1);
    assert(sub.place_on_sideline && sub.facing_x == 1.0f && sub.off == 0);
    assert(gaa_plan_substitution(profile, 1, 2, 0, 0, 0, GAA_SUB_NORMAL, &sub) == 0);

    assert(gaa_pick_tired(stam, off, 4, 3, 0.5f) == 2);
    assert(gaa_pick_tired(stam, off, 4, -1, 0.05f) == -1);
    assert(gaa_stamina_scale(1.0f) == 1.0f);
    assert(gaa_stamina_scale(0.0f) < 1.0f);
    assert(gaa_stamina_step(profile, 0.5f, 1, 1, 1.0f, 1.0f, 1.0f) > 0.5f);
    assert(gaa_stamina_step(profile, 0.2f, 0, 1, 1.0f, 1.0f, 1.0f) < 0.2f);
    assert(gaa_stamina_step(profile, 0.01f, 0, 1, 1.0f, 1.0f, 10.0f) == profile->stamina_floor);
    assert(gaa_scores_level(1, 0, 0, 3) == 1);
    assert(gaa_scores_level(1, 1, 0, 3) == 0);
    assert(fabsf(gaa_extra_time_stamina_floor(1) - 0.72f) < 1e-6f);
    assert(fabsf(gaa_extra_time_stamina_floor(2) - 0.65f) < 1e-6f);

    gaa_possession_tick(1.0f, 2.0f, 3.0f, 1, 1, 1, 0.5f, &poss);
    assert(poss.step_carrier == 1 && fabsf(poss.cpu_time - 1.5f) < 1e-5f);
    assert(fabsf(poss.team_time[1] - 3.5f) < 1e-5f && poss.team_time[0] == 0.0f);
    gaa_possession_tick(1.0f, 2.0f, 3.0f, 0, 1, 0, 0.5f, &poss);
    assert(poss.step_carrier == 0 && poss.cpu_time == 0.0f && poss.team_time[0] == 0.0f);

    gaa_shootout_tick(profile, 0, 0, 2, 0, 2, 3, 1, &so);
    assert(so.finished && so.winner == 0 && so.score0 == 3 && so.kicks0 == 3 && so.kicks1 == 3);
    gaa_shootout_tick(profile, 1, 0, 0, 0, 0, 0, 0, &so);
    assert(!so.finished && so.next_turn == 0 && so.next_round == 1);
    gaa_shootout_tick(profile, 0, 2, 3, 3, 5, 5, 1, &so);
    assert(!so.finished && so.kicks0 == 6 && so.next_turn == 1);
    gaa_shootout_tick(profile, 1, 2, 4, 3, 6, 5, 0, &so);
    assert(so.finished && so.winner == 0 && so.kicks1 == 6);

    half_s = profile->half_real_seconds;
    et_s = half_s * (profile->et_match_minutes / profile->half_match_minutes);
    minute = (int)(0.0f / half_s * 35.0f) + 0;
    assert(gaa_match_minute(profile, 1, 0.0f) == minute);
    assert(gaa_match_minute(profile, 2, 0.0f) == 35);
    assert(gaa_match_minute(profile, 3, 0.0f) == 70);
    assert(gaa_match_minute(profile, 4, et_s) == 70 + 10 + 10);
    assert(fabsf(gaa_period_seconds(profile, 1) - 300.0f) < 1e-4f);
    assert(fabsf(gaa_period_seconds(profile, 3) - (300.0f * 10.0f / 35.0f)) < 1e-4f);
    assert(fabsf(gaa_sin_bin_real_seconds(profile) - (600.0f * 300.0f / 2100.0f)) < 1e-3f);
    assert(fabsf(gaa_sin_bin_match_seconds(profile, gaa_sin_bin_real_seconds(profile)) - 600.0f) < 1e-2f);
    assert(gaa_match_minute(profile, 2, 10.0f) == gaa_match_minute(other, 2, 10.0f));

    acc = 0.0f; ticks = 0; dropped = 0; last = -1; dropped_s = 0.0f;
    assert(gaa_drive_fixed_step(&ticks, NULL, NULL, SPORTS_FIXED_DT, &acc, 0,
                                &dropped, &last, &dropped_s, count_tick) == 1);
    assert(ticks == 1 && last == 0 && dropped == 0);
    assert(gaa_drive_fixed_step(&ticks, NULL, NULL, SPORTS_FIXED_DT * 2.0f, &acc, 0,
                                &dropped, &last, &dropped_s, count_tick) == 2);
    assert(ticks == 3);
    assert(gaa_drive_fixed_step(&ticks, NULL, NULL, SPORTS_FIXED_DT, &acc, 1,
                                &dropped, &last, &dropped_s, count_tick) == 0);
    assert(ticks == 3 && last == 0);
}

static int settings_equal(const GaaMatchSettings *a, const GaaMatchSettings *b)
{
    return a->version == b->version && a->seed == b->seed &&
           a->difficulty == b->difficulty && a->assists == b->assists &&
           a->match_minutes == b->match_minutes && a->wind == b->wind &&
           a->referee_strictness == b->referee_strictness &&
           a->camera_preset == b->camera_preset &&
           a->hook_block_assist == b->hook_block_assist;
}

static void test_match_settings(void)
{
    GaaMatchSettings s, t;
    gaa_match_settings_default(&s);
    /* The default tier is today's behaviour: afl, Standard assists, 35-minute
       halves, wind on (today's weather wind), normal referee. (#825 non-goals:
       the default tier is not tuned here.) */
    assert(s.version == GAA_MATCH_SETTINGS_VERSION);
    assert(s.difficulty == GAA_DIFFICULTY_AFL);
    assert(s.assists == GAA_ASSISTS_STANDARD);
    assert(s.match_minutes == 35 && s.wind == 1 && s.referee_strictness == 1);
    assert(s.camera_preset == 0 && s.hook_block_assist == 0);

    /* Names match the aussie rules game's UI strings. */
    assert(strcmp(gaa_difficulty_name(GAA_DIFFICULTY_ROOKIE), "rookie") == 0);
    assert(strcmp(gaa_difficulty_name(GAA_DIFFICULTY_CLUB), "club") == 0);
    assert(strcmp(gaa_difficulty_name(GAA_DIFFICULTY_AFL), "afl") == 0);
    assert(strcmp(gaa_assist_profile_name(GAA_ASSISTS_ARCADE), "Arcade") == 0);
    assert(strcmp(gaa_assist_profile_name(GAA_ASSISTS_STANDARD), "Standard") == 0);
    assert(strcmp(gaa_assist_profile_name(GAA_ASSISTS_SIMULATION), "Simulation") == 0);

    /* The default tier is the identity; harder tiers never out-scale it. */
    const GaaDifficultyTuning *rookie = gaa_difficulty_tuning(GAA_DIFFICULTY_ROOKIE);
    const GaaDifficultyTuning *club = gaa_difficulty_tuning(GAA_DIFFICULTY_CLUB);
    const GaaDifficultyTuning *afl = gaa_difficulty_tuning(GAA_DIFFICULTY_AFL);
    assert(afl->reaction == 1.0f && afl->tackle_commit == 1.0f && afl->error == 1.0f &&
           afl->pressing == 1.0f && afl->stamina_drain == 1.0f);
    assert(rookie->reaction > club->reaction && club->reaction > afl->reaction);
    assert(rookie->tackle_commit > club->tackle_commit && club->tackle_commit > afl->tackle_commit);
    assert(rookie->error > club->error && club->error > afl->error);
    assert(rookie->pressing < club->pressing && club->pressing < afl->pressing);
    assert(rookie->stamina_drain >= club->stamina_drain && club->stamina_drain >= afl->stamina_drain);

    /* Hash: equality is exact and any field matters. */
    t = s;
    assert(gaa_match_settings_hash(&s) == gaa_match_settings_hash(&t));
    t.difficulty = GAA_DIFFICULTY_ROOKIE;
    assert(gaa_match_settings_hash(&s) != gaa_match_settings_hash(&t));
    t = s;
    t.seed = 42u;
    assert(gaa_match_settings_hash(&s) != gaa_match_settings_hash(&t));

    /* Standalone round trip. */
    s.difficulty = GAA_DIFFICULTY_CLUB;
    s.assists = GAA_ASSISTS_ARCADE;
    s.seed = 42u;
    s.match_minutes = 20;
    s.wind = 1;
    s.referee_strictness = 2;
    s.camera_preset = 3;
    s.hook_block_assist = 1;
    {
        char buf[512];
        assert(gaa_match_settings_save_text(&s, buf, sizeof buf));
        assert(gaa_match_settings_load_text(&t, buf));
        assert(settings_equal(&s, &t));
        assert(gaa_match_settings_hash(&s) == gaa_match_settings_hash(&t));
    }

    /* A partial (older) blob migrates: known keys overlay, the rest default. */
    GaaMatchSettings part;
    assert(gaa_match_settings_load_text(&part,
        "gaa_match_settings_v1=1\ndifficulty=0\nseed=7\n"));
    gaa_match_settings_default(&t);
    t.difficulty = GAA_DIFFICULTY_ROOKIE;
    t.seed = 7u;
    assert(settings_equal(&part, &t));
}

static void test_match_settings_summary(void)
{
    GaaMatchSettings s;
    char buf[160];

    /* The exact echo string both games draw on the pause screen and in match
     * summaries. */
    gaa_match_settings_default(&s);
    assert(gaa_match_settings_summary(&s, buf, sizeof buf) == (int)strlen(buf));
    assert(strcmp(buf, "afl - Standard - 35 min/half - Wind on - Ref normal - Cam 0") == 0);

    s.difficulty = GAA_DIFFICULTY_ROOKIE;
    s.assists = GAA_ASSISTS_ARCADE;
    s.match_minutes = 10;
    s.wind = 0;
    s.referee_strictness = 2;
    s.camera_preset = 3;
    s.hook_block_assist = 1;
    gaa_match_settings_summary(&s, buf, sizeof buf);
    assert(strcmp(buf, "rookie - Arcade - 10 min/half - Wind off - Ref strict - Cam 3 - Hook/block on") == 0);

    /* Truncation is safe and nul-terminated. */
    gaa_match_settings_default(&s);
    assert(gaa_match_settings_summary(&s, buf, 10) == 9);
    assert(buf[9] == '\0');
}

static void test_season_settings_migration(void)
{
    /* An old season save has no match_settings key: it loads with defaults. */
    const char *old_save =
        "gaa_season_v1=1\n"
        "sport=1\nuser_county=2\nactive_mode=1\nrng=99\n"
        "league_round=3\n";
    GaaSeasonState s;
    assert(gaa_season_load_text(&s, old_save));
    GaaMatchSettings d;
    gaa_match_settings_default(&d);
    assert(settings_equal(&s.match_settings, &d));
    assert(s.rng == 99u && s.league_round == 3);

    /* A new save round-trips the settings. */
    s.match_settings.difficulty = GAA_DIFFICULTY_ROOKIE;
    s.match_settings.assists = GAA_ASSISTS_ARCADE;
    s.match_settings.wind = 1;
    {
        char buf[8192];
        assert(gaa_season_save_text(&s, buf, sizeof buf));
        GaaSeasonState t;
        assert(gaa_season_load_text(&t, buf));
        assert(settings_equal(&t.match_settings, &s.match_settings));
        assert(gaa_match_settings_hash(&t.match_settings) ==
               gaa_match_settings_hash(&s.match_settings));
    }
}

static void test_shared_kernel(void)
{
    test_kernel_profile(gaa_profile_gaelic());
    test_kernel_profile(gaa_profile_hurling());
    assert(fabsf(gaa_penalty_spot_x(gaa_profile_gaelic(), 0) - 129.0f) < 1e-4f);
    assert(fabsf(gaa_penalty_spot_x(gaa_profile_hurling(), 0) - 120.0f) < 1e-4f);
    assert(fabsf(gaa_profile_gaelic()->ball_rest - 0.11f) < 1e-6f);
    assert(fabsf(gaa_profile_hurling()->ball_rest - 0.0365f) < 1e-6f);
}

int main(void)
{
    test_carry_steps_and_ring();
    test_symmetry_helpers();
    test_shared_kernel();
    test_rectangles_zones_and_tackle();
    test_cards_dissent_and_scoring();
    test_render_tiers();
    test_presentation_abi();
    test_season_save_rejects_incomplete_or_invalid_state();
    test_season_and_netplay();
    test_match_settings();
    test_match_settings_summary();
    test_season_settings_migration();
    puts("Shared GAA rules tests passed.");
    return 0;
}
