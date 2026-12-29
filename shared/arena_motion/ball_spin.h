#ifndef ARENA_BALL_SPIN_H
#define ARENA_BALL_SPIN_H
#include <math.h>
/* How a round ball is seen to turn. For drawing only: nothing here moves it.
 *
 * Off the boot it goes away turning backwards, end over end, and round as well if it is bent; off the hand the same but
 * slower. The grass takes hold of it each time it lands and turns it forwards, and once it is rolling it turns exactly as
 * fast as it goes. x, y, z are radians a second about those axes (y up). */
typedef struct ArenaBallSpin { float x, y, z; } ArenaBallSpin;
#define ARENA_SPIN_BOOT 1.3f        /* rad/s for each m/s it leaves at */
#define ARENA_SPIN_HAND 0.7f
#define ARENA_SPIN_BEND 11.0f       /* rad/s for a ball bent as far as it goes */
#define ARENA_SPIN_GRIP 0.6f        /* how much of the way to rolling one bounce takes it */

static inline void arena_ball_struck(ArenaBallSpin *s, float vx, float vy, float vz, float bend, int by_hand)
{
    float flat = sqrtf(vx * vx + vz * vz), rate = sqrtf(vx * vx + vy * vy + vz * vz) * (by_hand ? ARENA_SPIN_HAND : ARENA_SPIN_BOOT);
    s->x = flat > 0.1f ? -vz / flat * rate : 0.0f;
    s->z = flat > 0.1f ? vx / flat * rate : 0.0f;
    s->y = bend * ARENA_SPIN_BEND;
}
static inline void arena_ball_toward_rolling(ArenaBallSpin *s, float vx, float vz, float radius, float share)
{
    s->x += (vz / radius - s->x) * share;
    s->z += (-vx / radius - s->z) * share;
    s->y -= s->y * share * 0.5f;
}
/* Every frame it is loose. */
static inline void arena_ball_spin_step(ArenaBallSpin *s, float vx, float vz, float radius, int bounced, int in_flight, float dt)
{
    if (bounced) arena_ball_toward_rolling(s, vx, vz, radius, ARENA_SPIN_GRIP);
    if (!in_flight) arena_ball_toward_rolling(s, vx, vz, radius, 1.0f - expf(-dt / 0.06f));
    else { float k = expf(-0.12f * dt); s->x *= k; s->y *= k; s->z *= k; }
}
#endif
