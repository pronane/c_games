#ifndef HURLING_FULL_MATCH_CAPTURE_H
#define HURLING_FULL_MATCH_CAPTURE_H

#include "game.h"
#include "gaa_render_tier.h"
#include <stdint.h>
#include <stdio.h>

/* Stable, explicit local capture artifacts: footage is not auto-approved. */
int hurling_capture_path_is_safe(const char *path);
int hurling_capture_write_header(FILE *trace, uint32_t seed, int fps,
                                 GaaRenderTier tier, GaaWeatherMode weather,
                                 int width, int height, int quality,
                                 int post_fx, int gpu_skin);
int hurling_capture_write_checkpoint(FILE *trace, const GameState *game,
                                     int half, int match_minute, int frame_index,
                                     int fps);
int hurling_capture_write_manifest(const char *manifest_path,
                                   const char *video_path,
                                   const char *trace_path,
                                   uint32_t seed, int fps,
                                   GaaRenderTier tier, GaaWeatherMode weather,
                                   int quality, int post_fx, int gpu_skin,
                                   int frames, int completed, int encode_ok,
                                   int checkpoints);

#endif
