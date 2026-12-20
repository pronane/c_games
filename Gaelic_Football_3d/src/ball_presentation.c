#include "ball_presentation.h"
#include <math.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

GaelicBallPresentation gaelic_ball_presentation(float depth_m, float fov_deg, float viewport_h_px)
{
    GaelicBallPresentation out;
    float depth = depth_m < 0.5f ? 0.5f : depth_m;
    float fov = fov_deg;
    float h = viewport_h_px < 1.0f ? 1.0f : viewport_h_px;
    /* metres per pixel at the ball's depth on a perspective camera */
    float metres_per_px = 2.0f * depth * tanf((float)(fov * M_PI / 360.0)) / h;
    float scale = 6.0f * metres_per_px / GAELIC_BALL_MINOR_DIAMETER;
    if (scale < 1.0f) scale = 1.0f;
    if (scale > 2.5f) scale = 2.5f;
    out.scale = scale;
    out.minor_pixels = GAELIC_BALL_MINOR_DIAMETER * scale / metres_per_px;
    out.locator_metres = metres_per_px * 14.0f;
    return out;
}
