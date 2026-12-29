#include "ball_spin.h"
#include <stdio.h>
static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); puts(""); } } while (0)
/* forward turn, rad/s: + is the way it rolls */
static float forward(const ArenaBallSpin *s, float vx, float vz) { float v = sqrtf(vx * vx + vz * vz); return (s->x * vz - s->z * vx) / v; }
int main(void)
{
    const float r = 0.11f, dt = 1.0f / 60.0f;
    ArenaBallSpin s = { 0 }, hand = { 0 };
    float vx = 15.0f, vz = -9.0f, v = sqrtf(vx * vx + vz * vz), was, now;
    int i;
    arena_ball_struck(&s, vx, 12.0f, vz, 0.0f, 0);
    arena_ball_struck(&hand, 8.0f, 3.0f, 0.0f, 0.0f, 1);
    was = forward(&s, vx, vz);
    CHECK(was < -20.0f && was > -45.0f, "off the boot it turns %.1f rad/s, and should go backwards three to seven times a second", was);
    CHECK(forward(&hand, 8.0f, 0.0f) < 0.0f && forward(&hand, 8.0f, 0.0f) > 0.4f * was, "off the hand it is slower");
    for (i = 0; i < 120; i++) arena_ball_spin_step(&s, vx, vz, r, 0, 1, dt);
    CHECK(forward(&s, vx, vz) < 0.7f * was, "it keeps turning backwards in the air: %.1f", forward(&s, vx, vz));
    for (i = 0; i < 4; i++) {
        was = forward(&s, vx, vz);
        arena_ball_spin_step(&s, vx, vz, r, 1, 1, dt);
        now = forward(&s, vx, vz);
        CHECK(now > was && now <= v / r + 0.01f, "each bounce turns it forwards, never faster than it rolls: %.1f to %.1f", was, now);
    }
    for (i = 0; i < 60; i++) arena_ball_spin_step(&s, vx, vz, r, 0, 0, dt);
    CHECK(fabsf(forward(&s, vx, vz) * r - v) < 0.01f * v, "rolling at %.1f m/s it turns at %.1f", v, forward(&s, vx, vz) * r);
    arena_ball_struck(&s, vx, 12.0f, vz, -1.0f, 0);
    CHECK(s.y < -5.0f, "a bent ball turns about the upright too");
    arena_ball_struck(&s, 0.0f, 5.0f, 0.0f, 0.0f, 0);
    CHECK(s.x == 0.0f && s.z == 0.0f, "straight up: no way to turn");
    if (fails) return 1;
    puts("ball_spin_tests: all ok");
    return 0;
}
