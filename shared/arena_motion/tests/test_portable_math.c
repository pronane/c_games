/* #989 regression: deterministic transcendentals in arena_motion.c.
 *
 * The hybrid AI confidence gate consumes float features built from these
 * functions; libm expf/sinf/cosf drift between glibc/msvcrt and between glibc
 * releases flipped gate decisions and diverged match trajectories (#948,
 * #985, #989). am_sinf/am_cosf/am_expf are defined over IEEE-754 doubles with
 * only +,-,* and compile-time divisions, so under -ffp-contract=off their
 * float results are bit-identical on every platform and toolchain. This test
 * pins those bits: any accidental reintroduction of libm calls, changed
 * series ordering, or changed reduction constant fails here long before it
 * can shift a match golden.
 */
#include <stdio.h>
#include <string.h>
#include "../../sports_core/portable_math.h"

static unsigned fbits(float f)
{
    unsigned u;
    memcpy(&u, &f, 4);
    return u;
}

struct sin_cos_case { float x; unsigned sin_bits; unsigned cos_bits; };
struct exp_case { float x; unsigned exp_bits; };
struct atan2_case { float y; float x; unsigned bits; };
struct hypot_case { float a; float b; unsigned bits; };

/* Pinned from the #989 kernel design; regenerated only together with a
 * reviewed kernel change. Inputs cover quadrant reduction, negative angles,
 * large reductions and the documented clamps. */
static const struct sin_cos_case sc_cases[] = {
    { 0x0p+0f,        0x00000000u, 0x3f800000u },
    { 0x1.0c1524p-1f, 0x3f000000u, 0x3f5db3d7u }, /* pi/6 */
    { 0x1.921fb6p+0f, 0x3f800000u, 0xb33bbd2eu }, /* pi/2 */
    { 0x1.921fb6p+1f, 0xb3bbbd2eu, 0xbf800000u }, /* pi */
    { 0x1.2d97c8p+2f, 0xbf800000u, 0x324cde2eu }, /* 3pi/2 */
    { 0x1.921fb6p+2f, 0x343bbd2eu, 0x3f800000u }, /* 2pi */
    { -0x1.666666p-1f, 0xbf24eb73u, 0x3f43ccb3u },
    { 0x1.333334p+1f, 0x3f2ceb27u, 0xbf3cc5d7u },
    { 0x1.9p+6f,      0xbf01a12eu, 0x3f5cc0eeu }, /* 100 rad */
    { -0x1.34ap+10f,  0xbe14e299u, 0xbf7d4796u },
    { 0x1.e848p+19f,  0xbeb33259u, 0x3f6fcefdu }, /* 1e6 rad */
    { -0x1.312dp+23f, 0xbed7520au, 0xbf6842dfu }, /* -1e7 rad */
};

static const struct exp_case e_cases[] = {
    { -0x1.b8p+6f,     0x00000000u }, /* clamp: -> 0 */
    { -0x1.9p+5f,      0x1b692bebu },
    { -0x1.4p+3f,      0x383e6bceu },
    { -0x1p+0f,        0x3ebc5ab2u }, /* e^-1 */
    { -0x1.0624dep-10f, 0x3f7fbe7fu },
    { 0x0p+0f,         0x3f800000u },
    { 0x1p-1f,         0x3fd3094cu },
    { 0x1p+0f,         0x402df854u }, /* e */
    { 0x1.4p+3f,       0x46ac14eeu },
    { 0x1.4p+6f,       0x792abbceu }, /* e^80 */
    { 0x1.b7999ap+6f,  0x7f800000u }, /* float overflow -> +inf */
    { 0x1.b8p+6f,      0x7f800000u }, /* clamp: -> +inf */
};

static const struct atan2_case a2_cases[] = {
    { 0x0p+0f, 0x1p+0f, 0x00000000u },
    { 0x1p+0f, 0x1p+0f, 0x3f490fdbu }, /* pi/4 */
    { 0x1p+0f, -0x1p+0f, 0x4016cbe4u }, /* 3pi/4 */
    { -0x1p+0f, -0x1p+0f, 0xc016cbe4u }, /* -3pi/4 */
    { -0x1p+0f, 0x1p+0f, 0xbf490fdbu },
    { 0x1p+1f, 0x1.8p+1f, 0x3f168757u },
    { -0x1.4p+2f, 0x1p-1f, 0xbfbc4de9u },
    { 0x1.666666p-1f, -0x1.89999ap+3f, 0x40456c70u },
    { 0x1.cp+3f, -0x1.a9999ap+3f, 0x401527e1u },
    { -0x1.99999ap-4f, 0x0p+0f, 0xbfc90fdbu }, /* -pi/2 */
    { 0x0p+0f, 0x0p+0f, 0x00000000u },
    { 0x1.9p+6f, -0x1p+1f, 0x3fcb9f20u },
};

static const struct hypot_case hy_cases[] = {
    { 0x1.8p+1f, 0x1p+2f, 0x40a00000u }, /* 5 exactly */
    { -0x1.8p+1f, 0x1p+2f, 0x40a00000u },
    { 0x0p+0f, 0x0p+0f, 0x00000000u },
    { 0x1.99999ap-4f, 0x1.4484cp-100f, 0x3dcccccdu },
    { 0x1.93e594p+99f, 0x1.93e594p+99f, 0x718ecc90u },
    { 0x1.5af1d8p+66f, 0x1.5af1d8p+66f, 0x60f553b3u },
    { 0x1.6p+2f, -0x1.dp+2f, 0x41119a2au },
};

int main(void)
{
    size_t i;
    int fails = 0;

    for (i = 0; i < sizeof sc_cases / sizeof sc_cases[0]; ++i) {
        const struct sin_cos_case *c = &sc_cases[i];
        unsigned s = fbits(am_sinf(c->x)), co = fbits(am_cosf(c->x));
        if (s != c->sin_bits) {
            printf("FAIL am_sinf(%g) = 0x%08x, pinned 0x%08x\n", (double)c->x, s, c->sin_bits);
            ++fails;
        }
        if (co != c->cos_bits) {
            printf("FAIL am_cosf(%g) = 0x%08x, pinned 0x%08x\n", (double)c->x, co, c->cos_bits);
            ++fails;
        }
    }
    for (i = 0; i < sizeof e_cases / sizeof e_cases[0]; ++i) {
        const struct exp_case *c = &e_cases[i];
        unsigned e = fbits(am_expf(c->x));
        if (e != c->exp_bits) {
            printf("FAIL am_expf(%g) = 0x%08x, pinned 0x%08x\n", (double)c->x, e, c->exp_bits);
            ++fails;
        }
    }

    for (i = 0; i < sizeof a2_cases / sizeof a2_cases[0]; ++i) {
        const struct atan2_case *c = &a2_cases[i];
        unsigned v = fbits(am_atan2f(c->y, c->x));
        if (v != c->bits) {
            printf("FAIL am_atan2f(%g,%g) = 0x%08x, pinned 0x%08x\n", (double)c->y, (double)c->x, v, c->bits);
            ++fails;
        }
    }
    for (i = 0; i < sizeof hy_cases / sizeof hy_cases[0]; ++i) {
        const struct hypot_case *c = &hy_cases[i];
        unsigned v = fbits(am_hypotf(c->a, c->b));
        if (v != c->bits) {
            printf("FAIL am_hypotf(%g,%g) = 0x%08x, pinned 0x%08x\n", (double)c->a, (double)c->b, v, c->bits);
            ++fails;
        }
    }

    /* NaN clamps (deterministic, not libm domain-error side effects). */
    {
        float nan = 0.0f / 0.0f;
        if (fbits(am_sinf(nan)) != 0x00000000u || fbits(am_expf(nan)) != 0x00000000u) {
            printf("FAIL NaN clamp\n");
            ++fails;
        }
    }

    if (fails) {
        printf("test_portable_math: FAIL (%d mismatches)\n", fails);
        return 1;
    }
    printf("test_portable_math: ok (%d sin/cos, %d exp, %d atan2, %d hypot pins bit-exact)\n",
           (int)(sizeof sc_cases / sizeof sc_cases[0]),
           (int)(sizeof e_cases / sizeof e_cases[0]),
           (int)(sizeof a2_cases / sizeof a2_cases[0]),
           (int)(sizeof hy_cases / sizeof hy_cases[0]));
    return 0;
}
