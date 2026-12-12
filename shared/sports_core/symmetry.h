#ifndef SHARED_SPORTS_SYMMETRY_H
#define SHARED_SPORTS_SYMMETRY_H

/*
 * Pitch reflection used by the symmetry gate (#823).
 *
 * Home/away is a half-turn: (x, z) -> (length - x, width - z) and the teams
 * swap. Vectors negate. Spin is unchanged, because a half-turn keeps chirality.
 *
 * Left/right is a reflection through the length axis: z -> width - z, the
 * teams stay, and spin / lateral aim flip.
 *
 * Aussie Rules uses an origin-centred pitch, so its mirror is negation rather
 * than (length - x). The same two transforms apply. See symmetry_gate.ts.
 */

static float sports_sym_reflect_x(float length, float x)
{
    return length - x;
}

static float sports_sym_reflect_z(float width, float z)
{
    return width - z;
}

/* 1 when the two samples agree within an absolute epsilon. */
static int sports_sym_near(float a, float b, float eps)
{
    float d = a - b;
    if (d < 0.0f) d = -d;
    return d <= eps;
}

#endif
