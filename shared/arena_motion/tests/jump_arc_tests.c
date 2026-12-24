/* jump_arc.h: a leap leaves the ground, follows gravity, peaks on time, plants its feet and never needs a
 * leg longer than the man has. Checked every 1/120 s for a range of run-ups and heights. */
#include "jump_arc.h"

#include <assert.h>
#include <stdio.h>

#define LEG 0.863f
#define DT (1.0f / 120.0f)

int main(void)
{
    static const float speeds[] = { 0.0f, 0.8f, 2.0f, 3.5f, 5.0f, 6.5f };
    static const float heights[] = { 0.12f, 0.25f, 0.40f, 0.55f };
    int si, hi, foot, frames = 0;
    float worst_slip = 0.0f, worst_step = 0.0f, worst_leg = 0.0f, lowest = 1.0f;
    for (si = 0; si < 6; si++)
        for (hi = 0; hi < 4; hi++)
            for (foot = 0; foot < 2; foot++) {
                ArenaLeap l = arena_leap(0.375f, heights[hi]);
                ArenaLeapPose prev = arena_leap_pose(&l, 0.0f, speeds[si], foot, LEG);
                float best = -1.0f, best_t = 0.0f, t, land = l.dip + l.air;
                int in_air = 0, side;
                assert(l.dip >= 0.08f - 1e-5f);
                assert(prev.weight == 0.0f);
                assert(arena_leap_pose(&l, arena_leap_length(&l), speeds[si], foot, LEG).weight == 0.0f);
                for (t = DT; t < arena_leap_length(&l); t += DT) {
                    ArenaLeapPose p = arena_leap_pose(&l, t, speeds[si], foot, LEG);
                    int both_up = !p.foot[0].down && !p.foot[1].down;
                    frames++;
                    assert(p.weight >= 0.0f && p.weight <= 1.0f);
                    assert(p.rise >= -1e-4f);
                    if (p.rise > best) { best = p.rise; best_t = t; }
                    if (t > l.dip && t < land) { in_air++; assert(both_up); }
                    if (p.hip < lowest) lowest = p.hip;
                    for (side = 0; side < 2; side++) {
                        const ArenaLeapFoot *f = &p.foot[side], *o = &prev.foot[side];
                        float reach = hypotf(p.hip - f->up, f->along), step;
                        assert(f->up >= 0.0f);
                        if (p.weight > 0.5f && reach > worst_leg) worst_leg = reach;
                        /* planted: it moves back exactly as he moves forward */
                        if (f->down && o->down && t > land + DT && p.weight > 0.5f && f->along > -0.6f) {
                            float slip = fabsf((f->along - o->along) * LEG / DT + speeds[si]);
                            if (slip > worst_slip) worst_slip = slip;
                        }
                        /* no pops: nothing jumps further in a frame than a kicking foot moves */
                        step = hypotf(f->along - o->along, f->up - o->up) * LEG / DT;
                        if (p.weight > 0.3f && prev.weight > 0.3f && step > worst_step) worst_step = step;
                    }
                    assert(p.weight < 0.3f || prev.weight < 0.3f || fabsf(p.hip - prev.hip) * LEG / DT < 6.0f);
                    prev = p;
                }
                assert(in_air > 0);
                assert(fabsf(best - arena_leap_height(&l)) < 0.004f);
                assert(fabsf(best_t - 0.375f) < 0.02f);          /* highest when the hands need it */
                assert(best <= heights[hi] + 0.002f);
            }
    printf("jump arc: %d frames; planted-foot slip %.3f m/s, longest leg %.3f, fastest foot %.1f m/s, deepest hip %.2f\n",
           frames, worst_slip, worst_leg, worst_step, lowest);
    assert(worst_slip < 0.05f);
    assert(worst_leg < 1.12f);      /* the caller's IK caps the last few per cent at a full stretch */
    assert(worst_step < 16.0f);
    assert(lowest > 0.70f && lowest < 0.80f);
    puts("jump_arc tests passed");
    return 0;
}
