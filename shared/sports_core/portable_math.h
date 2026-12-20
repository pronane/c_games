/* #989 portable transcendentals - header-only, no libm dependency.
 * Deterministic float kernels used across the GAA/Aussie sims: IEEE-754
 * double +,-,* and compile-time divisions (sqrt is IEEE-exact), so with
 * -ffp-contract=off the float outputs are bit-identical across compilers,
 * platforms and libm versions. Pinned bit-for-bit by
 * shared/arena_motion/tests/test_portable_math.c.
 * Consumers: arena_motion.c, ball_physics.c, gaelic_keeper.c,
 * aussie_goal_line.c, gaa_kernel.c, Hurling_3d/src/game.c (relative includes).
 */
#ifndef PORTABLE_MATH_H
#define PORTABLE_MATH_H

#include <math.h> /* HUGE_VALF only */

/* ---- #989: deterministic transcendentals --------------------------------
 * The hybrid AI confidence gate consumes raw float features produced here.
 * glibc and msvcrt disagree in the last bits of expf/sinf/cosf (and glibc
 * itself changed between releases), which flips gate decisions and diverges
 * match trajectories (#989, historically #948/#985). These kernels use only
 * IEEE-754 double +, -, * and compile-time constant divisions; with
 * -ffp-contract=off (the repo's SIM_CFLAGS) they are bit-identical across
 * compilers, platforms and libm versions. Arguments are angles in radians or
 * small negative exponents; the double Taylor series are evaluated far inside
 * their convergence radius, so the float result is within a few ULP of libm
 * (well inside the AME pose-parity budgets).
 *
 * Out-of-domain inputs clamp deterministically: NaN -> 0, |angle| >= 2^24
 * -> 0 (no float that large carries meaningful radians).
 */
typedef char am_float_must_be_ieee754_double[(sizeof(double) == 8) ? 1 : -1];

static inline float am_sinf(float x)
{
    const double half_pi = 1.57079632679489661923132169163975144; /* nearest double */
    double xd = (double)x, y, y2, s;
    long n;
    int q;
    if (!(xd == xd) || xd <= -16777216.0 || xd >= 16777216.0) return 0.0f;
    n = (long)(xd * (2.0 / 3.14159265358979323846264338327950288) + (xd >= 0.0 ? 0.5 : -0.5));
    y = xd - (double)n * half_pi;
    y2 = y * y;
    s = y * (1.0 + y2 * (-1.0 / 6.0 + y2 * (1.0 / 120.0 + y2 * (-1.0 / 5040.0 + y2 *
        (1.0 / 362880.0 + y2 * (-1.0 / 39916800.0 + y2 * (1.0 / 6227020800.0)))))));
    q = (int)(n % 4); if (q < 0) q += 4;
    switch (q) {
        case 0: return (float)s;
        case 1: return (float)(1.0 + y2 * (-1.0 / 2.0 + y2 * (1.0 / 24.0 + y2 * (-1.0 / 720.0 + y2 *
                (1.0 / 40320.0 + y2 * (-1.0 / 3628800.0 + y2 * (1.0 / 479001600.0)))))));
        case 2: return (float)(-s);
        default: return (float)(-(1.0 + y2 * (-1.0 / 2.0 + y2 * (1.0 / 24.0 + y2 * (-1.0 / 720.0 + y2 *
                 (1.0 / 40320.0 + y2 * (-1.0 / 3628800.0 + y2 * (1.0 / 479001600.0))))))));
    }
}

static inline float am_cosf(float x)
{
    const double half_pi = 1.57079632679489661923132169163975144;
    double xd = (double)x, y, y2, s, c;
    long n;
    int q;
    if (!(xd == xd) || xd <= -16777216.0 || xd >= 16777216.0) return 1.0f;
    n = (long)(xd * (2.0 / 3.14159265358979323846264338327950288) + (xd >= 0.0 ? 0.5 : -0.5));
    y = xd - (double)n * half_pi;
    y2 = y * y;
    s = y * (1.0 + y2 * (-1.0 / 6.0 + y2 * (1.0 / 120.0 + y2 * (-1.0 / 5040.0 + y2 *
        (1.0 / 362880.0 + y2 * (-1.0 / 39916800.0 + y2 * (1.0 / 6227020800.0)))))));
    c = 1.0 + y2 * (-1.0 / 2.0 + y2 * (1.0 / 24.0 + y2 * (-1.0 / 720.0 + y2 *
        (1.0 / 40320.0 + y2 * (-1.0 / 3628800.0 + y2 * (1.0 / 479001600.0))))));
    q = (int)(n % 4); if (q < 0) q += 4;
    switch (q) {
        case 0: return (float)c;
        case 1: return (float)(-s);
        case 2: return (float)(-c);
        default: return (float)s;
    }
}

static inline float am_expf(float x)
{
    const double ln2 = 0.693147180559945309417232121458176568;
    double xd = (double)x, r, e, p2k;
    union { double d; unsigned long long u; } scale;
    long k;
    if (!(xd == xd)) return 0.0f;
    if (xd >= 110.0) return HUGE_VALF;
    if (xd <= -110.0) return 0.0f;
    k = (long)(xd / ln2 + (xd >= 0.0 ? 0.5 : -0.5));
    r = xd - (double)k * ln2;
    e = 1.0 + r * (1.0 + r * (1.0 / 2.0 + r * (1.0 / 6.0 + r * (1.0 / 24.0 + r * (1.0 / 120.0 +
        r * (1.0 / 720.0 + r * (1.0 / 5040.0 + r * (1.0 / 40320.0 + r * (1.0 / 362880.0 +
        r * (1.0 / 3628800.0 + r * (1.0 / 39916800.0)))))))))));
    /* 2^k for k in [-1074, 1023]; |k| < 160 after the clamps above. */
    scale.u = (unsigned long long)(k + 1023) << 52;
    p2k = scale.d;
    return (float)(e * p2k);
}

static inline float am_atan2f(float y, float x)
{
    const double half_pi = 1.57079632679489661923132169163975144;
    const double pi = 3.14159265358979323846264338327950288;
    double xd = (double)x, yd = (double)y, u, w, a;
    int i, folded;
    if (!(xd == xd) || !(yd == yd)) return 0.0f;
    if (xd == 0.0) {
        if (yd == 0.0) return 0.0f;
        return (float)(yd > 0.0 ? half_pi : -half_pi);
    }
    u = yd / xd;
    if (u < 0.0) u = -u;
    folded = u > 1.0;
    if (folded) u = 1.0 / u;
    /* atan(u) for u in [0,1]: halve the argument three times via
     * atan(u) = 2*atan(u/(1+sqrt(1+u*u))) (double sqrt is IEEE-exact and
     * deterministic), then a Taylor series at |u| < 0.2 (error < 1e-15). */
    for (i = 0; i < 3; ++i) u = u / (1.0 + sqrt(1.0 + u * u));
    w = u * (1.0 + u * u * (-1.0 / 3.0 + u * u * (1.0 / 5.0 + u * u * (-1.0 / 7.0 +
        u * u * (1.0 / 9.0 + u * u * (-1.0 / 11.0 + u * u * (1.0 / 13.0 + u * u * (-1.0 / 15.0))))))));
    a = folded ? half_pi - 8.0 * w : 8.0 * w;
    if ((yd < 0.0) != (xd < 0.0)) a = -a;
    if (xd > 0.0) return (float)a;
    return (float)(yd >= 0.0 ? a + pi : a - pi);
}

static inline float am_hypotf(float a, float b)
{
    double x = (double)a, y = (double)b;
    if (!(x == x) || !(y == y)) return 0.0f;
    x = x < 0.0 ? -x : x;
    y = y < 0.0 ? -y : y;
    if (x < y) { double t = x; x = y; y = t; }
    if (x == 0.0) return 0.0f;
    if (x >= 3.40282346638528859812e+38) return HUGE_VALF; /* overflow guard */
    {
        double r = y / x;
        return (float)(x * sqrt(1.0 + r * r));
    }
}


#endif /* PORTABLE_MATH_H */
