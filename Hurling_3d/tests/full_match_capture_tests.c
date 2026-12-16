#include "full_match_capture.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void test_safe_paths(void)
{
    assert(hurling_capture_path_is_safe("captures/match_01.mp4"));
    assert(!hurling_capture_path_is_safe("../outside.mp4"));
    assert(!hurling_capture_path_is_safe("capture;rm.mp4"));
    assert(!hurling_capture_path_is_safe("capture with spaces.mp4"));
}

static void test_trace_rows(void)
{
    FILE *fp = tmpfile();
    GameState game;
    char contents[2048];
    size_t n;
    assert(fp != NULL);
    game_init(&game);
    assert(hurling_capture_write_header(fp, 17u, 30, GAA_RENDER_TIER_BROADCAST,
                                       GAA_WEATHER_DAY, 1280, 720, 1, 1, 0));
    assert(hurling_capture_write_checkpoint(fp, &game, 1, 1, 256, 30));
    /* The 35-minute checkpoint is recorded on the rendered half-time frame. */
    assert(hurling_capture_write_checkpoint(fp, &game, 2, 35, 9000, 30));
    rewind(fp);
    n = fread(contents, 1, sizeof contents - 1, fp);
    contents[n] = '\0';
    assert(strstr(contents, "hurling-match-capture-trace-v1") != NULL);
    assert(strstr(contents, "\"seed\":17") != NULL);
    assert(strstr(contents, "\"capture_frame\":256") != NULL);
    assert(strstr(contents, "\"capture_time_seconds\":8.533") != NULL);
    assert(strstr(contents, "\"match_minute\":1") != NULL);
    assert(strstr(contents, "\"half\":2,\"minute_in_half\":0,\"match_minute\":35") != NULL);
    fclose(fp);
}

static void test_manifest_requires_all_gates(void)
{
    const char *path = "build/sim/full_match_capture_test_manifest.json";
    FILE *fp;
    char contents[1024];
    size_t n;
    assert(hurling_capture_write_manifest(path, "captures/test.mp4",
        "captures/test.mp4.trace.jsonl", 5u, 30, GAA_RENDER_TIER_LAPTOP,
        GAA_WEATHER_DAY, 1, 1, 0, 18000, 1, 1, 70));
    fp = fopen(path, "r");
    assert(fp != NULL);
    n = fread(contents, 1, sizeof contents - 1, fp);
    contents[n] = '\0';
    fclose(fp);
    assert(strstr(contents, "capture_complete_visual_review_pending") != NULL);
    assert(strstr(contents, "\"human_visual_approval\": false") != NULL);
    assert(strstr(contents, "\"expected_frames\": 18000") != NULL);
    assert(strstr(contents, "\"graphics_quality_index\": 1") != NULL);
    assert(strstr(contents, "\"post_fx_enabled\": true") != NULL);
    assert(strstr(contents, "\"skin_mode\": \"cpu\"") != NULL);
    assert(strstr(contents, "\"actual_match_minute_checkpoints\": 70") != NULL);
    assert(hurling_capture_write_manifest(path, "captures/test.mp4",
        "captures/test.mp4.trace.jsonl", 5u, 30, GAA_RENDER_TIER_LAPTOP,
        GAA_WEATHER_DAY, 1, 1, 0, 15, 0, 0, 1));
    fp = fopen(path, "r");
    assert(fp != NULL);
    n = fread(contents, 1, sizeof contents - 1, fp);
    contents[n] = '\0';
    fclose(fp);
    assert(strstr(contents, "incomplete_or_failed") != NULL);
    remove(path);
}

int main(void)
{
    test_safe_paths();
    test_trace_rows();
    test_manifest_requires_all_gates();
    puts("Hurling full-match capture metadata tests passed.");
    return 0;
}
