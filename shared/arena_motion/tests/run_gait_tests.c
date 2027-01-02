/* run_gait_tests.c - the running gait holds together at every speed a field sport uses. */
#include "../run_gait.h"

#include <stdio.h>

static int fails;
#define CHECK(ok, ...) do { if (!(ok)) { fails++; printf("FAIL " __VA_ARGS__); printf("\n"); } } while (0)

/* A man running a bend, braking hard and being knocked: the boot that is down stays put, and nothing jumps. */
static void grip(void)
{
    ArenaFootGrip f = { 0 };
    float x = 0.0f, z = 0.0f, yaw = 0.0f, phase = 0.0f, wasx = 0.0f, wasz = 0.0f, slip = 0.0f, bare = 0.0f, most = 0.0f, dt = 1.0f / 60.0f, bx = 0.0f, bz = 0.0f, offx = 0.0f, offz = 0.0f, jump = 0.0f, speed = 5.0f;
    int i, was = 0;
    for (i = 0; i < 1200; i++) {
        float moved = i % 200 == 100 ? 0.06f : 0.0f, wx, wz, d;
        ArenaGaitParams g;
        ArenaGaitFoot s;
        speed += fmaxf(-8.0f * dt, fminf(6.0f * dt, (i % 300 < 240 ? 5.0f : 2.0f) - speed));     /* brakes, and away again */
        yaw += (i % 400 < 200 ? 1.8f : -1.8f) * dt;
        x += sinf(yaw) * speed * dt + moved; z += cosf(yaw) * speed * dt;
        g = arena_gait_params(speed, 0.863f);
        phase = arena_gait_wrap(phase + g.cadence * dt);
        s = arena_gait_foot(&g, phase);
        wx = x + sinf(yaw) * s.along * 0.863f + cosf(yaw) * 0.1f; wz = z + cosf(yaw) * s.along * 0.863f - sinf(yaw) * 0.1f;
        arena_foot_grip(&f, s.down, wx, wz, yaw, 0.20f, dt);
        d = hypotf(wx + f.dx - wasx, wz + f.dz - wasz);
        if (s.down && was) { slip += d; bare += hypotf(wx - bx, wz - bz); }
        jump = fmaxf(jump, hypotf(f.dx - offx, f.dz - offz) - moved);
        most = fmaxf(most, hypotf(f.dx, f.dz));
        wasx = wx + f.dx; wasz = wz + f.dz; bx = wx; bz = wz; offx = f.dx; offz = f.dz; was = s.down;
    }
    printf("grip: slid %.2f m, %.2f without it; moved at most %.2f m\n", slip, bare, most);
    CHECK(slip < 0.15f * bare, "a planted boot slides %.2f m of %.2f", slip, bare);
    CHECK(most <= 0.2001f, "the boot is held %.2f m from the stride", most);
    CHECK(jump < 0.09f, "the hold jumps %.3f m in a frame", jump);
    arena_foot_grip(&f, 1, x, z, yaw, 0.20f, dt);
    arena_foot_grip(&f, 1, x + 30.0f, z, yaw, 0.20f, dt);
    CHECK(f.dx == 0.0f && f.dz == 0.0f, "a man put somewhere else drags his boot after him");
}

/* A man standing still turns half round, then shuffles sideways, then is left alone. */
static void small_steps(void)
{
    ArenaSmallSteps s = { 0 };
    const float dt = 1.0f / 60.0f;
    float px = 0.0f, yaw = 0.0f, slip = 0.0f, bare = 0.0f, most = 0.0f, jump = 0.0f, ax[2] = { 0 }, az[2] = { 0 }, bx[2] = { 0 }, bz[2] = { 0 }, at[2] = { 0 };
    int i, n, steps = 0, both = 0, late = 0, was[2] = { 0, 0 };
    const int none[2] = { 0, 0 };
    for (n = 0; n < 360; n++) {
        float x[2], z[2], v = n >= 150 && n < 240 ? 0.6f : 0.0f;
        if (n >= 20 && n < 80) yaw += 3.14159f / 60.0f;
        px += v * dt;
        for (i = 0; i < 2; i++) { float r = i ? 0.12f : -0.12f; x[i] = px + cosf(yaw) * r; z[i] = -sinf(yaw) * r; }
        arena_small_steps(&s, x, z, none, yaw, v, 0.0f, dt);
        both += s.foot[0].t > 0.0f && s.foot[1].t > 0.0f;
        for (i = 0; i < 2; i++) {
            float fx = x[i] + s.foot[i].dx, fz = z[i] + s.foot[i].dz, d = hypotf(fx - ax[i], fz - az[i]), fy = yaw + s.foot[i].turn;
            int up = s.foot[i].t > 0.0f;
            if (n && !up && !was[i]) { slip += d + 0.1f * fabsf(fy - at[i]); bare += hypotf(x[i] - bx[i], z[i] - bz[i]); }
            if (n) jump = fmaxf(jump, d);
            if (up && !was[i]) { steps++; late += n > 280; }
            most = fmaxf(most, hypotf(s.foot[i].dx, s.foot[i].dz));
            ax[i] = fx; az[i] = fz; bx[i] = x[i]; bz[i] = z[i]; at[i] = fy; was[i] = up;
        }
    }
    printf("small steps: %d, slid %.3f m, %.2f without them; a foot at most %.2f m from the pose\n", steps, slip, bare, most);
    CHECK(slip < 0.01f, "a standing foot slides %.3f m", slip);
    CHECK(bare > 0.2f, "nothing to hold: %.3f m", bare);
    CHECK(steps >= 6 && steps <= 24, "%d steps to turn round and go half a yard", steps);
    CHECK(!both, "both feet off the grass for %d frames", both);
    CHECK(!late, "he fidgets after he has stopped");
    CHECK(jump < 0.06f, "a foot jumps %.3f m in a frame", jump);
}

static void rapid_reversal(void)
{
    ArenaSmallSteps s = { 0 };
    const float dt = 1.0f / 60.0f;
    float yaw = 0.0f, px = 0.0f, pz = 0.0f;
    float ax[2] = { -0.12f, 0.12f }, az[2] = { 0.0f, 0.0f };
    float max_jump = 0.0f;
    int i, both = 0;
    const int off[2] = { 0, 0 };

    for (i = 0; i < 180; i++) {
        float x[2], z[2], vx, vz;
        if (i < 60) {
            vx = 5.0f; vz = 0.0f;
        } else if (i < 120) {
            yaw += 3.14159265f / 60.0f;
            vx = cosf(yaw) * 5.0f; vz = sinf(yaw) * 5.0f;
        } else {
            vx = -5.0f; vz = 0.0f;
        }
        px += vx * dt; pz += vz * dt;
        x[0] = px - 0.12f; z[0] = pz;
        x[1] = px + 0.12f; z[1] = pz;
        arena_small_steps(&s, x, z, off, yaw, vx, vz, dt);
        both += s.foot[0].t > 0.0f && s.foot[1].t > 0.0f;
        for (int side = 0; side < 2; side++) {
            float fx = x[side] + s.foot[side].dx;
            float fz = z[side] + s.foot[side].dz;
            float dx = fx - ax[side], dz = fz - az[side];
            if (sqrtf(dx * dx + dz * dz) > max_jump)
                max_jump = sqrtf(dx * dx + dz * dz);
            ax[side] = fx; az[side] = fz;
        }
    }
    CHECK(!both, "both feet lift during the rapid reversal");
    CHECK(max_jump < 0.30f, "rapid reversal jumps a foot %.3f m", max_jump);
}

int main(void)
{
    grip();
    small_steps();
    rapid_reversal();
    const float leg = 0.863f;
    float speed, last_cadence = 0.0f, last_lift = 0.0f;
    for (speed = 1.0f; speed <= 9.01f; speed += 0.25f) {
        ArenaGaitParams g = arena_gait_params(speed, leg);
        const int n = 2000;
        float slip = 0.0f, reach = 0.0f, lift = 0.0f, spread = 0.0f, jump = 0.0f;
        int i, both = 0, none = 0;
        ArenaGaitFoot last = arena_gait_foot(&g, (float)(n - 1) / (float)n);
        for (i = 0; i < n; i++) {
            float phase = (float)i / (float)n, dt = 1.0f / ((float)n * g.cadence);
            ArenaGaitFoot l = arena_gait_foot(&g, phase), r = arena_gait_foot(&g, phase + 0.5f);
            float hip = arena_gait_hip(&g, phase);
            float dist = sqrtf((hip - l.up) * (hip - l.up) + l.along * l.along);
            if (l.down && last.down) {      /* a planted foot must track the ground */
                float v = (l.along - last.along) * leg / dt + speed;
                if (fabsf(v) > slip) slip = fabsf(v);
            }
            if (fabsf(l.along - last.along) + fabsf(l.up - last.up) > jump) jump = fabsf(l.along - last.along) + fabsf(l.up - last.up);
            if (dist > reach) reach = dist;
            if (l.up > lift) lift = l.up;
            if (fabsf(l.along - r.along) > spread) spread = fabsf(l.along - r.along);
            both += l.down && r.down;
            none += !l.down && !r.down;
            CHECK(l.up >= 0.0f, "%.2f m/s: foot under the ground at phase %.3f", speed, phase);
            last = l;
        }
        CHECK(slip < 0.03f, "%.2f m/s: planted foot slides at %.3f m/s", speed, slip);
        CHECK(reach < 1.0f, "%.2f m/s: ankle %.3f leg lengths from the hip", speed, reach);
        CHECK(jump < 0.02f, "%.2f m/s: foot jumps %.3f leg lengths in one step of %d", speed, jump, n);
        CHECK(spread < 1.30f, "%.2f m/s: feet %.2f leg lengths apart is a lunge", speed, spread);
        CHECK(g.cadence > last_cadence, "%.2f m/s: step rate must rise with speed", speed);
        CHECK(lift >= last_lift - 0.001f, "%.2f m/s: heel recovery must not fall with speed", speed);
        if (speed <= 1.5f) CHECK(none == 0, "%.2f m/s: walking has no flight phase", speed);
        if (speed >= 3.0f) CHECK(both == 0 && none > n / 10, "%.2f m/s: running needs a flight phase", speed);
        {   /* a loose ankle: the toe points back behind him, never into the grass, and never jumps */
            float was = 0.0f, most = 0.0f, step = 0.0f;
            for (i = 1; i <= n; i++) {
                float phase = (float)i / (float)n;
                ArenaGaitFoot f = arena_gait_foot(&g, phase);
                float hip = arena_gait_hip(&g, phase), dist = sqrtf((hip - f.up) * (hip - f.up) + f.along * f.along);
                float shin = acosf(fminf(dist, 1.0f)) - atan2f(f.along, hip - f.up);        /* two even bones */
                float room = (0.085f + f.up * leg) / 0.20f, pitch = arena_gait_loose_pitch(&g, phase, shin, room);
                CHECK(pitch >= f.pitch - 1e-5f, "%.2f m/s: a loose ankle lifts the toe at %.3f", speed, phase);
                if (f.down) CHECK(fabsf(pitch - f.pitch) < 1e-5f, "%.2f m/s: a loose ankle moves a planted foot", speed);
                if (pitch > f.pitch + 0.01f) CHECK(sinf(fminf(pitch, 1.5708f)) <= room + 1e-3f, "%.2f m/s: toe in the grass at %.3f", speed, phase);
                if (!f.down && pitch - shin > most) most = pitch - shin;
                if (fabsf(pitch - f.pitch - was) > step) step = fabsf(pitch - f.pitch - was);      /* what it adds */
                was = pitch - f.pitch;
            }
            CHECK(step < 0.02f, "%.2f m/s: the loose foot jumps %.3f", speed, step);
            if (speed >= 3.0f) CHECK(most > 0.35f, "%.2f m/s: the trailing foot stays square to the shin (%.2f)", speed, most);
        }
        last_cadence = g.cadence;
        last_lift = lift;
    }
    if (fails) return 1;
    printf("run_gait_tests: all ok, 1 to 9 m/s\n");
    return 0;
}
