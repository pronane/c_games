#include "full_match_capture.h"
#include <string.h>

int hurling_capture_path_is_safe(const char *path)
{
    size_t i, n;
    if (!path || !*path) return 0;
    n = strlen(path);
    if (n >= 340 || strstr(path, "..")) return 0;
    for (i = 0; i < n; i++) {
        unsigned char c = (unsigned char)path[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '/' || c == '.' ||
              c == '_' || c == '-')) return 0;
    }
    return 1;
}

int hurling_capture_write_header(FILE *trace, uint32_t seed, int fps,
                                 GaaRenderTier tier, GaaWeatherMode weather,
                                 int width, int height, int quality,
                                 int post_fx, int gpu_skin)
{
    if (!trace || fps <= 0 || width <= 0 || height <= 0 ||
        quality < 0 || post_fx < 0 || post_fx > 1 || gpu_skin < 0 || gpu_skin > 1) return 0;
    fprintf(trace,
            "{\"schema\":\"hurling-match-capture-trace-v1\","
            "\"seed\":%u,\"simulation_tick_hz\":60,\"simulation_steps_per_frame\":2,"
            "\"capture_fps\":%d,\"input_width\":%d,\"input_height\":%d,"
            "\"encoded_width\":960,\"encoded_height\":540,"
            "\"render_tier\":\"%s\",\"weather\":\"%s\","
            "\"graphics_quality_index\":%d,\"post_fx_enabled\":%s,"
            "\"skin_mode\":\"%s\","
            "\"event_enum_source\":\"Hurling_3d/src/game.h:GameEvent\","
            "\"scope\":\"70-minute regulation fixture (no extra time)\","
            "\"audio_included\":false,\"visual_review\":\"required\"}\n",
            seed, fps, width, height, gaa_render_tier_id(tier), gaa_weather_id(weather),
            quality, post_fx ? "true" : "false", gpu_skin ? "gpu" : "cpu");
    return ferror(trace) == 0;
}

int hurling_capture_write_checkpoint(FILE *trace, const GameState *game,
                                     int half, int match_minute, int frame_index,
                                     int fps)
{
    if (!trace || !game || half < 1 || half > 2 ||
        (half == 1 && (match_minute < 1 || match_minute > 34)) ||
        (half == 2 && (match_minute < 35 || match_minute > 70)) ||
        frame_index < 0 || fps <= 0) return 0;
    fprintf(trace,
            "{\"type\":\"minute_checkpoint\",\"half\":%d,"
            "\"minute_in_half\":%d,\"match_minute\":%d,"
            "\"capture_frame\":%d,\"capture_time_seconds\":%.3f,"
            "\"state_hash\":\"%08x\",\"goals\":[%d,%d],"
            "\"points\":[%d,%d],\"event_enum_id\":%d}\n",
            half, half == 1 ? match_minute : match_minute - 35,
            match_minute, frame_index, (double)frame_index / (double)fps,
            game_state_hash(game), game->team_goals[0], game->team_goals[1],
            game->team_points[0], game->team_points[1], (int)game->event);
    return ferror(trace) == 0;
}

int hurling_capture_write_manifest(const char *manifest_path,
                                   const char *video_path,
                                   const char *trace_path,
                                   uint32_t seed, int fps,
                                   GaaRenderTier tier, GaaWeatherMode weather,
                                   int quality, int post_fx, int gpu_skin,
                                   int frames, int completed, int encode_ok,
                                   int checkpoints)
{
    FILE *fp;
    int pass;
    if (!hurling_capture_path_is_safe(manifest_path) ||
        !hurling_capture_path_is_safe(video_path) ||
        !hurling_capture_path_is_safe(trace_path) || fps <= 0 || frames < 0 ||
        quality < 0 || post_fx < 0 || post_fx > 1 || gpu_skin < 0 || gpu_skin > 1)
        return 0;
    pass = completed && encode_ok && frames == fps * 600 && checkpoints == 70;
    fp = fopen(manifest_path, "w");
    if (!fp) return 0;
    fprintf(fp,
            "{\n  \"schema\": \"hurling-full-match-capture-manifest-v1\",\n"
            "  \"status\": \"%s\",\n  \"video\": \"%s\",\n"
            "  \"trace\": \"%s\",\n  \"seed\": %u,\n"
            "  \"scope\": \"70-minute regulation fixture (no extra time)\",\n"
            "  \"capture_fps\": %d,\n  \"expected_frames\": %d,\n"
            "  \"render_tier\": \"%s\",\n  \"weather\": \"%s\",\n"
            "  \"graphics_quality_index\": %d,\n  \"post_fx_enabled\": %s,\n"
            "  \"skin_mode\": \"%s\",\n  \"frames_written\": %d,\n"
            "  \"expected_match_minute_checkpoints\": 70,\n"
            "  \"actual_match_minute_checkpoints\": %d,\n"
            "  \"audio_included\": false,\n  \"encode_ok\": %s,\n"
            "  \"simulation_complete\": %s,\n"
            "  \"human_visual_review\": \"pending\",\n"
            "  \"human_visual_approval\": false\n}\n",
            pass ? "capture_complete_visual_review_pending" : "incomplete_or_failed",
            video_path, trace_path, seed, fps, fps * 600, gaa_render_tier_id(tier),
            gaa_weather_id(weather), quality, post_fx ? "true" : "false",
            gpu_skin ? "gpu" : "cpu", frames, checkpoints,
            encode_ok ? "true" : "false", completed ? "true" : "false");
    if (fclose(fp) != 0) return 0;
    return 1;
}
