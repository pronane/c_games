/* painted_crowd.h - a texture of seated people for stadium stands (raylib).
 *
 * Put one strip of it along every seat row: eight rows of 32 people, supporters of each side and a mixed, thinner row.
 * The space between people is see-through, so the row behind shows and the stand reads as full.  Same idea as
 * aussies_rules_3d/src/render/crowd.ts.  Deterministic: the same picture every time.
 *
 * Usage: v = band/CROWD_BANDS at the top of the strip, (band+1)/CROWD_BANDS at the bottom; one u repeat is
 * CROWD_SEATS*CROWD_SEAT_W metres; discard below about 0.45 alpha.  See buildStand in Hurling_3d/src/stadium.c. */
#ifndef PAINTED_CROWD_H
#define PAINTED_CROWD_H
#include "raylib.h"
#include <math.h>

#define CROWD_SEATS 32           /* people across one texture repeat */
#define CROWD_BANDS 8            /* painted rows: 0-2 home colours, 3-5 away colours, 6-7 mixed with empty seats */
#define CROWD_SEAT_W 0.54f

static unsigned int pc_hash(unsigned int x) { x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16; return x; }
static float pc_rnd(unsigned int a, unsigned int b) { return (float)(pc_hash(a * 73856093U ^ pc_hash(b + 0x9e3779b9U)) & 0xFFFFFF) / 16777215.0f; }
static float pc_clamp(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
static Color pc_shade(Color c, float k)
{
    return (Color){ (unsigned char)pc_clamp(c.r * k, 0, 255), (unsigned char)pc_clamp(c.g * k, 0, 255), (unsigned char)pc_clamp(c.b * k, 0, 255), c.a };
}
static float pc_cover(float d) { return pc_clamp(0.5f - d, 0.0f, 1.0f); }                 /* d: distance outside the shape, pixels */
static float pc_ellipse(float x, float y, float rx, float ry)
{
    float k = sqrtf(x * x / (rx * rx) + y * y / (ry * ry));
    return (k - 1.0f) * fminf(rx, ry);
}
static void pc_blend(Color *p, Color c, float a)
{
    p->a = (unsigned char)fmaxf(p->a, 255.0f * a);
    if (a > 0.0f && p->a < 255) a = 1.0f;                    /* edge of the figure: its own colour, not the gloom */
    p->r = (unsigned char)(p->r + (c.r - p->r) * a); p->g = (unsigned char)(p->g + (c.g - p->g) * a); p->b = (unsigned char)(p->b + (c.b - p->b) * a);
}

static Image pc_paint_crowd(void)
{
    enum { CW = 64, CH = 128 };
    static const Color coat[] = { { 27, 42, 71, 255 }, { 22, 24, 29, 255 }, { 42, 45, 52, 255 }, { 74, 79, 89, 255 }, { 124, 130, 140, 255 },
        { 165, 164, 158, 255 }, { 205, 200, 190, 255 }, { 49, 73, 58, 255 }, { 93, 74, 58, 255 }, { 150, 118, 52, 255 } };
    static const Color home[] = { { 30, 62, 150, 255 }, { 38, 84, 186, 255 }, { 226, 228, 232, 255 } };
    static const Color away[] = { { 158, 26, 34, 255 }, { 186, 40, 44, 255 }, { 226, 224, 220, 255 } };
    static const Color skin[] = { { 227, 185, 152, 255 }, { 213, 165, 130, 255 }, { 201, 150, 118, 255 }, { 148, 98, 63, 255 }, { 96, 62, 40, 255 } };
    static const Color hair[] = { { 26, 21, 18, 255 }, { 44, 33, 26, 255 }, { 74, 52, 35, 255 }, { 122, 90, 52, 255 }, { 150, 78, 40, 255 }, { 141, 138, 134, 255 } };
    Image im = GenImageColor(CW * CROWD_SEATS, CH * CROWD_BANDS, BLACK);
    Color *px = im.data;
    for (int b = 0; b < CROWD_BANDS; b++) for (int i = 0; i < CROWD_SEATS; i++) {
        unsigned int id = (unsigned)(b * 97 + i) * 7919u + 17u;
        const Color *mine = b < 3 ? home : b < 6 ? away : (i & 1) ? home : away;
        int empty = pc_rnd(id, 1) < (b < 6 ? 0.03f : 0.16f), fan = pc_rnd(id, 2) < (b < 6 ? 0.52f : 0.25f);
        Color top = fan ? mine[(int)(pc_rnd(id, 3) * 2.99f)] : coat[(int)(pc_rnd(id, 3) * 9.99f)];
        Color face = skin[(int)(powf(pc_rnd(id, 4), 1.6f) * 4.99f)], cap = pc_rnd(id, 5) < 0.28f ? mine[(int)(pc_rnd(id, 6) * 2.99f)] : hair[(int)(pc_rnd(id, 6) * 5.99f)];
        float cx = CW * (0.5f + (pc_rnd(id, 7) - 0.5f) * 0.12f), hr = CW * (0.185f + pc_rnd(id, 8) * 0.03f), hy = CH * (0.17f + pc_rnd(id, 9) * 0.07f);
        float shoulder = hy + hr * 1.75f, halfW = CW * (0.38f + pc_rnd(id, 10) * 0.05f);
        int scarf = !empty && pc_rnd(id, 11) < 0.22f;
        for (int y = 0; y < CH; y++) for (int x = 0; x < CW; x++) {
            Color *p = &px[(b * CH + y) * im.width + i * CW + x];
            float v = (float)y / CH, fx = x + 0.5f - cx, fy = y + 0.5f;
            *p = (Color){ (unsigned char)(40 - 22 * v), (unsigned char)(50 - 26 * v), (unsigned char)(70 - 34 * v), 0 };   /* gloom between people, see-through */
            if (empty) { if (fabsf(fx) < CW * 0.38f && v > 0.40f) *p = (Color){ 46, 68, 122, 255 }; continue; }   /* empty seat */
            {   /* rounded shoulders, darker down the body */
                float sx = fmaxf(fabsf(fx) - (halfW - 14.0f), 0.0f), sy = fmaxf(shoulder + 14.0f - fy, 0.0f);
                float d = sqrtf(sx * sx + sy * sy) - 14.0f, k = 1.0f - 0.35f * pc_clamp((fy - shoulder) / (CH - shoulder), 0, 1) - 0.12f * fabsf(fx) / halfW;
                pc_blend(p, pc_shade(top, k), pc_cover(d));
            }
            if (fabsf(fx) < hr * 0.55f && fy > hy && fy < shoulder + 5) pc_blend(p, pc_shade(face, 0.8f), 1.0f);
            if (scarf) pc_blend(p, mine[(x / 7) & 1 ? 1 : 2], pc_cover(pc_ellipse(fx, fy - shoulder - 3, hr * 1.25f, 6.0f)));
            pc_blend(p, pc_shade(face, 1.0f - 0.16f * pc_clamp((fy - hy) / hr, 0, 1)), pc_cover(pc_ellipse(fx, fy - hy, hr * 0.88f, hr * 1.18f)));
            if (fy < hy - hr * 0.18f || (fabsf(fx) > hr * 0.72f && fy < hy + hr * 0.3f)) pc_blend(p, cap, pc_cover(pc_ellipse(fx, fy - hy + 1, hr, hr * 1.24f)));
        }
    }
    return im;
}

#endif
