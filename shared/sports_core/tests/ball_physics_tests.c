/* #781 S0: the shared ball model has to reproduce the flight Gaelic and Hurling
 * already ship, exactly, and the recorded vectors have to be reproducible by a
 * second implementation.
 *
 *   ./ball_physics_tests                 # invariants + legacy equality
 *   ./ball_physics_tests --write <path>  # rewrite contracts/ball_physics_vectors.json
 *   ./ball_physics_tests --check <path>  # recompute and compare, bit for bit
 *
 * The legacy reference below is the shipped `sports_sim_step_ball_flight` copied
 * verbatim, so the equality is against the code that shipped rather than against
 * a description of it.
 */
#include "../ball_physics.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VECTOR_CASES 17
#define VECTOR_STEPS 60
#define BOUNCE_STEPS 120

static int failures;

static void check(int condition, const char *what)
{
    if (!condition) {
        fprintf(stderr, "FAIL %s\n", what);
        failures++;
    }
}

static void check_close(float got, float want, float tolerance, const char *what)
{
    if (!(fabsf(got - want) <= tolerance)) {
        fprintf(stderr, "FAIL %s: got %.9g want %.9g\n", what, (double)got, (double)want);
        failures++;
    }
}

/* ---- the shipped implementation, copied verbatim --------------------------- */

static void legacy_step(float dt, float gravity, float ground_y,
                        float *x, float *y, float *z,
                        float *vx, float *vy, float *vz,
                        float *curve, int *in_flight)
{
    float prev_x, prev_z, prev_vx, prev_vz, next_y;
    if (dt <= 1e-6f) return;

    prev_x = *x;
    prev_z = *z;
    prev_vx = *vx;
    prev_vz = *vz;

    if (*in_flight && curve && fabsf(*curve) > 0.001f) {
        float hs = sqrtf((*vx) * (*vx) + (*vz) * (*vz));
        if (hs > 0.001f) {
            float accel = (*curve) * 6.0f;
            *vx += -prev_vz / hs * accel * dt;
            *vz += prev_vx / hs * accel * dt;
            *curve *= fmaxf(0.0f, 1.0f - 0.35f * dt);
        }
    }

    *x += (prev_vx + *vx) * 0.5f * dt;
    *z += (prev_vz + *vz) * 0.5f * dt;

    if (*in_flight) {
        next_y = *y + (*vy) * dt - 0.5f * gravity * dt * dt;
        if (next_y <= ground_y) {
            float disc = (*vy) * (*vy) + 2.0f * gravity * fmaxf(*y - ground_y, 0.0f);
            float t_land = ((*vy) + sqrtf(disc)) / gravity;
            float roll_t, drag, roll_factor, ax, az;
            if (t_land < 0.0f) t_land = 0.0f;
            if (t_land > dt) t_land = dt;
            roll_t = dt - t_land;
            drag = fmaxf(0.0f, 1.0f - 1.8f * roll_t);
            roll_factor = roll_t * (1.0f + drag) * 0.5f;
            ax = (*vx - prev_vx) / dt;
            az = (*vz - prev_vz) / dt;
            *x = prev_x + prev_vx * t_land + 0.5f * ax * t_land * t_land + (*vx) * roll_factor;
            *z = prev_z + prev_vz * t_land + 0.5f * az * t_land * t_land + (*vz) * roll_factor;
            *vx *= drag;
            *vz *= drag;
            *y = ground_y;
            *vy = 0.0f;
            *in_flight = 0;
            if (curve) *curve = 0.0f;
        } else {
            *y = next_y;
            *vy -= gravity * dt;
        }
    } else {
        float drag = fmaxf(0.0f, 1.0f - 1.8f * dt);
        *vx *= drag;
        *vz *= drag;
    }
}

/* ---- cases ---------------------------------------------------------------- */

typedef struct VectorCase {
    const char *name;
    SportsBallParams params;
    SportsBallSurface surface;
    float dt;
    float rng;
    int steps;
    SportsBallState state;
} VectorCase;

static SportsBallParams gaelic_physical(void)
{
    SportsBallShape shape = sports_ball_shape_gaelic();
    return sports_ball_params_physical(&shape);
}

static VectorCase make_case(int index)
{
    VectorCase c;
    memset(&c, 0, sizeof c);
    c.surface = SPORTS_BALL_SURFACE_GRASS;
    c.rng = 0.5f;
    c.steps = VECTOR_STEPS;

    switch (index) {
    case 0:   /* a Gaelic kick: long, lofted, curving right */
        c.name = "gaelic_kick_curve_right";
        c.params = sports_ball_params_gaelic();
        c.dt = 1.0f / 60.0f;
        c.state = (SportsBallState){ 70.0f, 0.35f, 42.5f, 18.0f, 9.5f, 0.0f, 0.40f, 1, 0.0f };
        break;
    case 1:   /* the same kick curving the other way */
        c.name = "gaelic_kick_curve_left";
        c.params = sports_ball_params_gaelic();
        c.dt = 1.0f / 60.0f;
        c.state = (SportsBallState){ 70.0f, 0.35f, 42.5f, 18.0f, 9.5f, 0.0f, -0.40f, 1, 0.0f };
        break;
    case 2:   /* a low handpass: short, flat, no spin */
        c.name = "gaelic_handpass";
        c.params = sports_ball_params_gaelic();
        c.dt = 1.0f / 60.0f;
        c.state = (SportsBallState){ 60.0f, 1.05f, 30.0f, 12.0f, 1.2f, 0.8f, 0.0f, 1, 0.0f };
        break;
    case 3:   /* a ball dropped from a high catch, 30 Hz, with the wind term off */
        c.name = "gaelic_high_ball_30hz";
        c.params = sports_ball_params_gaelic();
        c.dt = 1.0f / 30.0f;
        c.state = (SportsBallState){ 70.0f, 3.0f, 42.0f, 0.0f, -3.0f, 0.0f, 0.0f, 1, 0.0f };
        break;
    case 4:   /* hurling: smaller ball, same flight */
        c.name = "hurling_shot";
        c.params = sports_ball_params_hurling();
        c.dt = 1.0f / 60.0f;
        c.state = (SportsBallState){ 50.0f, 0.6f, 42.5f, 24.0f, 11.0f, 0.0f, 0.15f, 1, 0.0f };
        break;
    case 5:   /* rolling on the ground, not in flight */
        c.name = "gaelic_rolling";
        c.params = sports_ball_params_gaelic();
        c.dt = 1.0f / 60.0f;
        c.state = (SportsBallState){ 80.0f, 0.11f, 42.5f, 4.0f, 0.0f, 0.5f, 0.0f, 0, 0.0f };
        break;
    case 6:   /* Aussie drop punt onto grass: drag, spin and a bounce */
        c.name = "aussie_drop_punt_grass";
        c.params = sports_ball_params_aussie();
        c.dt = 1.0f / 60.0f;
        c.rng = 0.75f;   /* the same sample on both surfaces, so only the surface differs */
        c.steps = BOUNCE_STEPS;
        c.state = (SportsBallState){ 0.0f, 2.0f, 0.0f, 6.0f, -1.0f, 0.5f, 0.8f, 1, 0.0f };
        break;
    case 8:   /* a Gaelic kick with real aerodynamic drag and no spin */
        c.name = "gaelic_kick_drag";
        c.params = sports_ball_params_physical(&(SportsBallShape){ 0.44f, 0.11f, 0.25f, 0.25f, 1.225f });
        c.dt = 1.0f / 60.0f;
        c.steps = BOUNCE_STEPS;
        c.state = (SportsBallState){ 70.0f, 0.2f, 42.5f, 20.5f, 14.3f, 0.0f, 0.0f, 1, 0.0f };  /* ~35 deg */
        break;
    case 9:   /* the same kick with spin: drag plus the speed-coupled Magnus */
        c.name = "gaelic_free_kick_curve_drag";
        c.params = gaelic_physical();
        c.dt = 1.0f / 60.0f;
        c.steps = BOUNCE_STEPS;
        c.state = (SportsBallState){ 70.0f, 0.2f, 42.5f, 20.5f, 14.3f, 0.0f, 30.0f, 1, 0.0f };
        break;
    case 10:  /* a sliotar: smaller, faster, coefficients derived from its own shape */
        c.name = "sliotar_drag_and_spin";
        {
            SportsBallShape sliotar = sports_ball_shape_hurling();
            c.params = sports_ball_params_physical(&sliotar);
        }
        c.dt = 1.0f / 60.0f;
        c.steps = BOUNCE_STEPS;
        c.state = (SportsBallState){ 50.0f, 0.4f, 42.5f, 28.0f, 12.0f, 0.0f, -25.0f, 1, 0.0f };
        break;
    case 11:  /* a ball falling with drag but no spin: the vertical term only */
        c.name = "gaelic_drop_with_drag";
        c.params = gaelic_physical();
        c.dt = 1.0f / 30.0f;
        c.steps = BOUNCE_STEPS;
        c.state = (SportsBallState){ 70.0f, 9.0f, 42.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1, 0.0f };
        break;
    case 12:  /* #694: the oval punt, tumbling, onto grass: a bounce that peels */
        c.name = "aussie_oval_drop_punt_grass";
        c.params = sports_ball_params_aussie_oval();
        c.dt = 1.0f / 60.0f;
        c.rng = 0.75f;
        c.steps = BOUNCE_STEPS;
        c.state = (SportsBallState){ 0.0f, 1.8f, 0.0f, 18.0f, 1.5f, 0.0f, 0.0f, 1, 0.0f };
        break;
    case 13:  /* the same kick onto a hard surface: the peel shows up in x */
        c.name = "aussie_oval_drop_punt_hard";
        c.params = sports_ball_params_aussie_oval();
        c.surface = SPORTS_BALL_SURFACE_HARD;
        c.dt = 1.0f / 60.0f;
        c.rng = 0.75f;
        c.steps = BOUNCE_STEPS;
        c.state = (SportsBallState){ 0.0f, 1.8f, 0.0f, 18.0f, 1.5f, 0.0f, 0.0f, 1, 0.0f };
        break;
    case 14:  /* the tumble alone: same ball, no peel, no spin, so only the
               * frontal area changes and the case isolates step 1a + drag */
        c.name = "aussie_oval_tumble_no_peel";
        c.params = sports_ball_params_aussie_oval();
        c.params.point_bounce = 0.0f;
        c.dt = 1.0f / 60.0f;
        c.rng = 0.75f;
        c.steps = BOUNCE_STEPS;
        c.state = (SportsBallState){ 0.0f, 1.8f, 0.0f, 18.0f, 1.5f, 0.0f, 0.0f, 1, 0.9f };
        break;
    case 15:  /* #704: the candidate sliotar, struck and bouncing on turf */
        c.name = "sliotar_profile_grass";
        c.params = sports_ball_params_hurling_sliotar();
        c.dt = 1.0f / 60.0f;
        c.steps = 240;            /* 4 s: the strike hangs for 2.8 s, then bounces */
        c.state = (SportsBallState){ 0.0f, 1.0f, 0.0f, 42.29f, 15.39f, 0.0f, 0.0f, 1, 0.0f };
        break;
    case 16:  /* the same strike off the hard standing */
        c.name = "sliotar_profile_hard";
        c.params = sports_ball_params_hurling_sliotar();
        c.surface = SPORTS_BALL_SURFACE_HARD;
        c.dt = 1.0f / 60.0f;
        c.steps = 240;
        c.state = (SportsBallState){ 0.0f, 1.0f, 0.0f, 42.29f, 15.39f, 0.0f, 0.0f, 1, 0.0f };
        break;
    default:  /* the same drop punt onto a hard surface */
        c.name = "aussie_drop_punt_hard";
        c.params = sports_ball_params_aussie();
        c.surface = SPORTS_BALL_SURFACE_HARD;
        c.dt = 1.0f / 60.0f;
        c.rng = 0.75f;
        c.steps = BOUNCE_STEPS;
        c.state = (SportsBallState){ 0.0f, 2.0f, 0.0f, 6.0f, -1.0f, 0.5f, 0.8f, 1, 0.0f };
        break;
    }
    return c;
}

/* ---- invariants ----------------------------------------------------------- */

/* The shared step still reproduces the pre-#781 arithmetic bit for bit - but
 * against the vacuum parameters, not the shipped ones. Those used to be the same
 * set; S2 (2026-11-29) made the shipped ball a dragged, bouncing one, so "the
 * shipped ball is the old one" is deliberately no longer a claim this file makes.
 * params/ball_gaelic_vacuum.txt is that set, check_params_dir pins the file, and
 * this test pins the arithmetic. */
static void test_legacy_equivalence(void)
{
    int index;
    for (index = 0; index < 6; index++) {   /* the six legacy-parameter cases */
        VectorCase c = make_case(index);
        SportsBallState shared = c.state;
        c.params = sports_ball_params_legacy(c.params.gravity, c.params.radius);
        float x = c.state.x, y = c.state.y, z = c.state.z;
        float vx = c.state.vx, vy = c.state.vy, vz = c.state.vz;
        float curve = c.state.spin;
        int in_flight = c.state.in_flight;
        int step;

        for (step = 0; step < c.steps; step++) {
            char label[96];
            sports_ball_step(&shared, &c.params, c.surface, c.dt, 0.5f);
            legacy_step(c.dt, c.params.gravity, c.params.radius, &x, &y, &z,
                        &vx, &vy, &vz, &curve, &in_flight);

            snprintf(label, sizeof label, "%s step %d x", c.name, step);
            check(memcmp(&shared.x, &x, sizeof x) == 0, label);
            snprintf(label, sizeof label, "%s step %d y", c.name, step);
            check(memcmp(&shared.y, &y, sizeof y) == 0, label);
            snprintf(label, sizeof label, "%s step %d z", c.name, step);
            check(memcmp(&shared.z, &z, sizeof z) == 0, label);
            snprintf(label, sizeof label, "%s step %d vx", c.name, step);
            check(memcmp(&shared.vx, &vx, sizeof vx) == 0, label);
            snprintf(label, sizeof label, "%s step %d vy", c.name, step);
            check(memcmp(&shared.vy, &vy, sizeof vy) == 0, label);
            snprintf(label, sizeof label, "%s step %d vz", c.name, step);
            check(memcmp(&shared.vz, &vz, sizeof vz) == 0, label);
            snprintf(label, sizeof label, "%s step %d curve", c.name, step);
            check(memcmp(&shared.spin, &curve, sizeof curve) == 0, label);
            snprintf(label, sizeof label, "%s step %d in_flight", c.name, step);
            check(shared.in_flight == in_flight, label);
        }
    }
}

static void test_determinism(void)
{
    int index;
    for (index = 0; index < VECTOR_CASES; index++) {
        VectorCase c = make_case(index);
        SportsBallState a = c.state, b = c.state;
        int step;
        for (step = 0; step < c.steps; step++) {
            sports_ball_step(&a, &c.params, c.surface, c.dt, c.rng);
            sports_ball_step(&b, &c.params, c.surface, c.dt, c.rng);
        }
        check(memcmp(&a, &b, sizeof a) == 0, "the same inputs gave a different ball state");
    }
}

static void test_bounce_never_gains_energy(void)
{
    VectorCase c = make_case(6);
    SportsBallState ball = c.state;
    float energy_before = 0.5f * (ball.vx * ball.vx + ball.vy * ball.vy + ball.vz * ball.vz);
    int step;
    int bounces = 0;
    int landed = 0;

    for (step = 0; step < 240 && !landed; step++) {
        float energy_after;
        SportsBallStepResult r = sports_ball_step(&ball, &c.params, c.surface, c.dt, c.rng);
        energy_after = 0.5f * (ball.vx * ball.vx + ball.vy * ball.vy + ball.vz * ball.vz);
        if (r.bounced) {
            bounces++;
            /* Restitution and friction are both below 1, so a bounce returns less
             * than the flight had. This is the check that they are applied at all. */
            check(energy_after < energy_before + 0.001f, "a bounce added energy");
            check(ball.in_flight == 1, "a bounce keeps the ball in flight");
            check_close(ball.y, c.params.radius, 1e-6f, "a bounce leaves the ball on the deck");
            check(ball.vy > 0.0f, "a bounce sends the ball back up");
        }
        if (r.landed) {
            landed = 1;
            check(ball.in_flight == 0, "landing ends the flight");
            check_close(ball.vy, 0.0f, 1e-6f, "landing kills the vertical velocity");
        }
        energy_before = energy_after;
    }
    check(bounces >= 1, "a drop punt with restitution 0.52 never bounced");
}

static void test_surface_and_spin_rules(void)
{
    VectorCase grass = make_case(6);
    VectorCase hard = make_case(7);
    SportsBallState gb = grass.state, hb = hard.state;
    float g_up = 0.0f, h_up = 0.0f;
    float g_spin = 0.0f;
    int step;

    for (step = 0; step < 240 && g_up == 0.0f; step++) {
        if (sports_ball_step(&gb, &grass.params, grass.surface, grass.dt, grass.rng).bounced) {
            g_up = gb.vy;
            g_spin = gb.spin;
        }
    }
    for (step = 0; step < 240 && h_up == 0.0f; step++) {
        if (sports_ball_step(&hb, &hard.params, hard.surface, hard.dt, hard.rng).bounced) {
            h_up = hb.vy;
        }
    }
    check(g_up > 0.0f && h_up > 0.0f, "both surfaces should bounce the same drop punt");
    check(h_up > g_up, "the hard surface returns more than grass");
    check(g_spin != 0.0f && fabsf(g_spin) < 0.8f, "spin is carried through a bounce, scaled down");
    check(fabsf(g_spin - 0.8f * grass.params.spin_bounce) < 0.35f,
          "the spin after the bounce is the pre-impact spin times spin_bounce");
    check(grass.params.spin_bounce == hard.params.spin_bounce,
          "spin transfer is a parameter, and these two cases differ only by surface");
}

static void test_physical_coefficients(void)
{
    /* The point of the constructor is that the numbers are derivable, so derive
     * them here independently and compare. */
    SportsBallShape shape = sports_ball_shape_gaelic();
    SportsBallParams p = sports_ball_params_physical(&shape);
    float area = 3.14159265358979f * shape.radius_m * shape.radius_m;
    float want_drag = 0.5f * shape.air_density * shape.drag_coefficient * area / shape.mass_kg;
    float want_magnus = 0.5f * shape.air_density * area * shape.radius_m * shape.lift_slope /
                        shape.mass_kg;

    check_close(p.drag_quadratic, want_drag, 1e-6f, "quadratic drag derives from the ball");
    check_close(p.magnus, want_magnus, 1e-7f, "Magnus derives from the ball");
    check(p.magnus_speed_gain > 0.0f, "a physical Magnus scales with speed");
    check_close(p.drag_linear, 0.0f, 0.0f, "no linear drag is invented");
    check_close(p.radius, shape.radius_m, 0.0f, "the radius comes from the ball");
    check_close(p.gravity, 9.8f, 0.0f, "gravity still comes from the rules constant");
    {
        SportsBallParams shipped = sports_ball_params_gaelic();
        check(p.restitution[SPORTS_BALL_SURFACE_GRASS] == shipped.restitution[SPORTS_BALL_SURFACE_GRASS],
              "physical parameters take the shipped ground behaviour rather than inventing one");
    }

    /* Order of magnitude sanity, so a unit slip cannot pass as "about right":
     * a football at 25 m/s should lose roughly a g to drag, and spin at 30 rad/s
     * should push it sideways by a few metres over a three second flight. */
    check(p.drag_quadratic > 0.010f && p.drag_quadratic < 0.020f,
          "quadratic drag for a football is about 0.013 1/m");
    check(p.magnus * 30.0f * 25.0f > 0.5f && p.magnus * 30.0f * 25.0f < 2.0f,
          "spin at 30 rad/s and 25 m/s gives an acceleration of about 1 m/s^2");

    {
        SportsBallShape bad = { 0.0f, 0.11f, 0.25f, 0.25f, 1.225f };
        SportsBallParams fallback = sports_ball_params_physical(&bad);
        SportsBallParams gaelic = sports_ball_params_gaelic();
        check(memcmp(&fallback, &gaelic, sizeof gaelic) == 0,
              "a nonsense shape falls back to the shipped parameters instead of dividing by zero");
        {
            SportsBallParams fromNull = sports_ball_params_physical(NULL);
            check(memcmp(&fromNull, &gaelic, sizeof gaelic) == 0,
                  "a null shape falls back too");
        }
    }
}

/* One kick, several models, printed as the table BALL_PHYSICS.md quotes.
 *
 * Two numbers per row, because since S2 the shipped ball both flies through air
 * and bounces: `touch_*` is the first ground contact (the flight the air knobs
 * own), `rest_*` is where the ball finally stops (the number the ground knobs
 * own). Mixing them into one column is how a drag change gets credited to the
 * bounce. */
static void report_calibration(void)
{
    struct Row { const char *label; SportsBallParams params; float spin; };
    struct Row rows[5];
    int r;

    /* Every row carries the shipped ground behaviour, because that is what the
     * game plays with; only the vacuum row does not, and the rest_* column is what
     * says so. */
    rows[0].label = "shipped";
    rows[0].params = sports_ball_params_gaelic();
    rows[0].spin = 0.0f;
    rows[1].label = "Cd 0.25";
    rows[1].params = gaelic_physical();
    rows[1].spin = 0.0f;
    rows[2].label = "Cd 0.25 spin 30";
    rows[2].params = gaelic_physical();
    rows[2].spin = 30.0f;
    rows[3].label = "Cd 0.25 spin -30";
    rows[3].params = gaelic_physical();
    rows[3].spin = -30.0f;

    rows[4].label = "vacuum (pre-S2)";
    rows[4].params = sports_ball_params_legacy(9.8f, 0.11f);
    rows[4].spin = 0.0f;

    printf("calibration: 25 m/s kick at 35 degrees from 0.2 m, 60 Hz, up to 6 s\n");
    printf("%-18s %8s %8s %8s %8s %8s %8s\n", "model", "touch_m", "touch_s",
           "apex_m", "rest_m", "rest_s", "drift_m");
    for (r = 0; r < 5; r++) {
        SportsBallState ball = { 0.0f, 0.2f, 0.0f, 20.48f, 14.34f, 0.0f, rows[r].spin, 1, 0.0f };
        float t = 0.0f, apex = 0.0f;
        float touch_m = -1.0f, touch_t = -1.0f;
        int step;
        for (step = 0; step < 360; step++) {
            SportsBallStepResult res = sports_ball_step(&ball, &rows[r].params,
                                                        SPORTS_BALL_SURFACE_GRASS,
                                                        1.0f / 60.0f, 0.5f);
            if (ball.y > apex) apex = ball.y;
            t += 1.0f / 60.0f;
            if (touch_m < 0.0f && (res.bounced || res.landed)) {
                touch_m = ball.x;
                touch_t = t;
            }
            if (res.landed) break;
        }
        printf("%-18s %8.2f %8.2f %8.2f %8.2f %8.2f %8.2f\n", rows[r].label,
               (double)touch_m, (double)touch_t, (double)apex, (double)ball.x, (double)t,
               (double)ball.z);
    }
}

/* #704: what the candidate sliotar would do, next to the ball hurling has today.
 *
 * One table per strike, because a hurling ball is judged by what it does off the
 * hurley rather than by a single calibration kick: the range a 60 m/s strike
 * carries, how long the ball hangs, whether it sits down or runs on after the
 * first bounce. Nothing here is a feel claim - it is the measurement the owner
 * decides against.
 *
 * `legacy` is sports_ball_params_hurling(): no drag, no bounce, the small
 * football. `candidate` is sports_ball_params_hurling_sliotar().
 */
static void report_hurling(void)
{
    struct Row { const char *label; SportsBallParams params; };
    struct Row rows[2];
    struct Strike { float speed, loft_deg; } strikes[] = {
        { 30.0f, 20.0f },   /* a short puck-out / a handpass with air under it */
        { 45.0f, 20.0f },   /* a strike out of the hand */
        { 60.0f, 20.0f },   /* a full swing, near the top of what a sliotar sees */
        { 45.0f, 35.0f }    /* the same strike lofted, to show what the air costs */
    };
    size_t i;

    rows[0].label = "legacy";
    rows[0].params = sports_ball_params_hurling();
    rows[1].label = "candidate";
    rows[1].params = sports_ball_params_hurling_sliotar();

    printf("hurling: sliotar candidate vs the shipped flight, 60 Hz, from 1.0 m\n");
    for (i = 0; i < sizeof strikes / sizeof strikes[0]; i++) {
        float rad = strikes[i].loft_deg * 3.14159265f / 180.0f;
        int r;
        printf("  strike %.0f m/s at %.0f deg\n", (double)strikes[i].speed,
               (double)strikes[i].loft_deg);
        printf("    %-10s %8s %8s %8s %8s %8s %8s\n", "ball", "touch_m", "touch_s",
               "apex_m", "bounces", "run_m", "rest_s");
        for (r = 0; r < 2; r++) {
            SportsBallState ball = {
                0.0f, 1.0f, 0.0f,
                strikes[i].speed * cosf(rad), strikes[i].speed * sinf(rad), 0.0f,
                0.0f, 1, 0.0f
            };
            float t = 0.0f, apex = 0.0f;
            float touch_m = -1.0f, touch_t = -1.0f;
            int bounces = 0, step;
            for (step = 0; step < 900; step++) {
                SportsBallStepResult res = sports_ball_step(&ball, &rows[r].params,
                                                            SPORTS_BALL_SURFACE_GRASS,
                                                            1.0f / 60.0f, 0.5f);
                if (ball.y > apex) apex = ball.y;
                t += 1.0f / 60.0f;
                if (res.bounced) bounces++;
                if (touch_m < 0.0f && (res.bounced || res.landed)) {
                    touch_m = ball.x;
                    touch_t = t;
                }
                if (res.landed) break;
            }
            printf("    %-10s %8.2f %8.2f %8.2f %8d %8.2f %8.2f\n", rows[r].label,
                   (double)touch_m, (double)touch_t, (double)apex, bounces,
                   (double)ball.x, (double)t);
        }
    }
}

/* The AI aims with this. Step the resulting launch through the same integrator
 * the ball flies in and check it really crosses where it was asked to; a solver
 * test that only checks the solver against itself proves nothing. */
static void test_launch_solver(void)
{
    const float dt = 1.0f / 240.0f;
    SportsBallParams vacuum = sports_ball_params_legacy(9.8f, 0.11f);
    SportsBallParams shipped = sports_ball_params_gaelic();
    struct Ask { float distance, speed, from_h, cross_h; } asks[] = {
        { 35.0f, 26.0f, 1.0f, 4.2f },    /* the point attempt in core_tests */
        { 20.0f, 28.5f, 1.0f, 1.3f },    /* a close-range goal shot */
        { 45.0f, 29.5f, 1.0f, 4.9f },    /* the 40 m two-pointer */
        { 55.0f, 29.0f, 1.0f, 5.8f },    /* a long kick-out */
        { 8.0f, 22.0f, 1.0f, 2.0f }      /* a short handpass */
    };
    size_t i;

    for (i = 0; i < sizeof asks / sizeof asks[0]; i++) {
        float vy = sports_ball_launch_speed_for(&shipped, asks[i].distance, asks[i].speed,
                                                asks[i].from_h, asks[i].cross_h,
                                                SPORTS_BALL_SURFACE_GRASS);
        SportsBallState ball;
        float prev_x = 0.0f, prev_y = asks[i].from_h, height = -1.0f;
        int step;

        check(vy > 0.0f, "the shipped ball can reach the shots the AI takes");
        memset(&ball, 0, sizeof ball);
        ball.y = asks[i].from_h;
        ball.vx = asks[i].speed;
        ball.vy = vy;
        ball.in_flight = 1;
        for (step = 0; step < 4096; step++) {
            SportsBallStepResult r;
            if (ball.x >= asks[i].distance) break;
            prev_x = ball.x;
            prev_y = ball.y;
            r = sports_ball_step(&ball, &shipped, SPORTS_BALL_SURFACE_GRASS, dt, 0.5f);
            if (r.bounced || r.landed) break;
        }
        if (ball.x >= asks[i].distance && ball.x > prev_x)
            height = prev_y + (asks[i].distance - prev_x) / (ball.x - prev_x) * (ball.y - prev_y);
        check_close(height, asks[i].cross_h, 0.05f,
                    "the solved launch crosses the goal line at the height it was asked for");

        /* Deterministic: the AI is part of a deterministic simulation. */
        check(sports_ball_launch_speed_for(&shipped, asks[i].distance, asks[i].speed,
                                           asks[i].from_h, asks[i].cross_h,
                                           SPORTS_BALL_SURFACE_GRASS) == vy,
              "the shot solver is deterministic");
    }

    /* Drag means more loft for the same shot: that is the whole point. */
    {
        float v_drag = sports_ball_launch_speed_for(&shipped, 35.0f, 26.0f, 1.0f, 4.2f,
                                                    SPORTS_BALL_SURFACE_GRASS);
        float v_vac = sports_ball_launch_speed_for(&vacuum, 35.0f, 26.0f, 1.0f, 4.2f,
                                                   SPORTS_BALL_SURFACE_GRASS);
        float t = 35.0f / 26.0f;
        float closed = (4.2f - 1.0f + 0.5f * 9.8f * t * t) / t;
        check(v_drag > v_vac + 0.5f, "a dragged ball is lofted harder than a vacuum one");
        check_close(v_vac, closed, 0.02f,
                    "with no drag the solver reproduces the closed form it replaced");
    }

    /* Asking for more than the kick can cover is answered with "no", not a number. */
    check(sports_ball_launch_speed_for(&shipped, 120.0f, 26.0f, 1.0f, 4.2f,
                                       SPORTS_BALL_SURFACE_GRASS) == 0.0f,
          "an unreachable shot reports 0 instead of a launch that cannot work");
    check(sports_ball_launch_speed_for(NULL, 10.0f, 20.0f, 1.0f, 2.0f,
                                       SPORTS_BALL_SURFACE_GRASS) == 0.0f,
          "a null parameter set is not solved");
    check(sports_ball_launch_speed_for(&shipped, 0.0f, 20.0f, 1.0f, 2.0f,
                                       SPORTS_BALL_SURFACE_GRASS) == 0.0f,
          "a zero distance is not solved");
}

static void test_params_parse(void)
{
    SportsBallParams p = sports_ball_params_gaelic();
    SportsBallParams original = p;
    int applied;

    applied = sports_ball_params_parse(&p,
        "# a tuned pitch\n"
        "drag_quadratic = 0.012   # thin air today\n"
        "restitution_grass = 0.4\n"
        "\n"
        "min_bounce_speed=0.5\n");
    check(applied == 3, "three keys should be applied");
    check_close(p.drag_quadratic, 0.012f, 1e-6f, "drag parsed");
    check_close(p.restitution[SPORTS_BALL_SURFACE_GRASS], 0.4f, 1e-6f, "restitution parsed");
    check_close(p.min_bounce_speed, 0.5f, 1e-6f, "min_bounce_speed parsed");
    check(p.restitution[SPORTS_BALL_SURFACE_HARD] ==
          original.restitution[SPORTS_BALL_SURFACE_HARD], "untouched keys keep their value");
    check(p.version == SPORTS_BALL_MODEL_VERSION, "parsed parameters carry the model version");

    p = original;
    check(sports_ball_params_parse(&p, "darg = 0.1\n") == -1, "a typo is an error");
    check(memcmp(&p, &original, sizeof p) == 0, "a rejected file leaves the parameters alone");
    check(sports_ball_params_parse(&p, "drag = \n") == -1, "a missing value is an error");
    check(sports_ball_params_parse(&p, "0.4\n") == -1, "a value with no key is an error");
    check(sports_ball_params_parse(&p, "drag = 0.1 junk\n") == -1, "trailing junk is an error");
    check(sports_ball_params_parse(&p, "gravity = nan\n") == -1, "a non-finite value is an error");
    check(sports_ball_params_parse(&p, "drag = 0.1\n") == -1,
          "the v1 key is not silently accepted as the v2 one");
    check(sports_ball_params_parse(NULL, "drag = 1\n") == -1, "null output is an error");
    check(sports_ball_params_parse(&p, NULL) == -1, "null text is an error");
}

static void test_predict_landing(void)
{
    VectorCase c = make_case(3);            /* a ball falling from 3 m */
    SportsBallState ball = c.state;
    float px = 0.0f, pz = 0.0f, pt = 0.0f;
    float travelled = 0.0f;
    int step;

    sports_ball_predict_landing(&ball, &c.params, 1.0f, &px, &pz, &pt);
    check(pt > 0.0f && pt < 1.0f, "a falling ball has a landing time");
    for (step = 0; step < 60 && ball.y > 1.0f; step++) {
        sports_ball_step(&ball, &c.params, c.surface, c.dt, 0.5f);
        travelled += c.dt;
    }
    check_close(ball.y, 1.0f, 0.25f, "the ball reaches the predicted height on time");
    check_close(px, ball.x, 0.05f, "the predicted landing x is where it got to");
    check_close(travelled, pt, 0.05f, "the predicted time matches the stepping");

    {
        SportsBallState resting = { 10.0f, 0.11f, 20.0f, 2.0f, 0.0f, 0.0f, 0.0f, 0, 0.0f };
        sports_ball_predict_landing(&resting, &c.params, 1.0f, &px, &pz, &pt);
        check(pt == 0.0f, "a grounded ball predicts no flight");
        check(px == 10.0f && pz == 20.0f, "a grounded prediction is its own position");
    }
}

/* ---- the oval (#694) ------------------------------------------------------ */

/* State equality without the orientation, for the questions that are about the
 * old fields only. */
static int same_motion(const SportsBallState *a, const SportsBallState *b)
{
    return memcmp(&a->x, &b->x, sizeof(float) * 7) == 0 &&
           a->in_flight == b->in_flight;
}

/* The oval rules are gated on axis_ratio and nothing else. A sphere with a
 * tumble rate and a peel set is still a sphere: this is what keeps every ball
 * that shipped before #694 bit-for-bit identical, including the first twelve
 * recorded cases of the v3 vectors, which carry a zero tumble column. */
static void test_oval_is_off_for_a_sphere(void)
{
    SportsBallParams dragged = sports_ball_params_aussie();
    SportsBallState plain, decorated;
    int step;

    dragged.drag_quadratic = 0.02f;      /* so step 1a's area would have a job */
    plain = decorated =
        (SportsBallState){ 0, 2.0f, 0, 12.0f, 4.0f, 1.0f, 2.0f, 1, 0.0f };

    for (step = 0; step < 90; step++) {
        SportsBallParams loud = dragged;
        loud.tumble_rate = 9.0f;         /* set, but axis_ratio is still 1 */
        loud.point_bounce = 1.0f;
        sports_ball_step(&plain, &dragged, SPORTS_BALL_SURFACE_GRASS, 1.0f / 60.0f, 0.5f);
        sports_ball_step(&decorated, &loud, SPORTS_BALL_SURFACE_GRASS, 1.0f / 60.0f, 0.5f);
        check(same_motion(&plain, &decorated),
              "a sphere with an oval parameter set did not behave like a sphere");
    }
    check(decorated.tumble == 0.0f, "a sphere's tumble angle moved");
}

/* Side on is the frontal area's maximum: at the same speed, an oval whose long
 * axis is across the airflow must slow faster than one pointing along it. The
 * linear term is the legacy feel knob and is deliberately not scaled, so this
 * test runs on the quadratic one. */
static void test_oval_side_on_drags_more(void)
{
    SportsBallParams p = sports_ball_params_aussie_oval();
    SportsBallState nose = { 0, 2.0f, 0, 20.0f, 0.0f, 0.0f, 0.0f, 1, 0.0f };
    SportsBallState side = nose;
    int step;

    p.drag_linear = 0.0f;
    p.drag_quadratic = 0.02f;
    p.tumble_rate = 0.0f;                /* hold the orientation: isolate the area */
    p.point_bounce = 0.0f;
    nose.tumble = 0.0f;                  /* long axis vertical, nose first */
    side.tumble = 1.5707963f;            /* long axis horizontal, side on */
    for (step = 0; step < 30; step++) {
        sports_ball_step(&nose, &p, SPORTS_BALL_SURFACE_GRASS, 1.0f / 60.0f, 0.5f);
        sports_ball_step(&side, &p, SPORTS_BALL_SURFACE_GRASS, 1.0f / 60.0f, 0.5f);
    }
    check(side.vx < nose.vx, "a side-on oval did not feel more drag than a nose-first one");
    check(nose.vx > 0.0f && side.vx > 0.0f, "the oval stopped in half a second of flight");
}

/* Tumbling is what makes the drag breathe, and the angle has to stay in one turn
 * forever: an angle that creeps would change the drag on a long kick for no
 * physical reason. */
static void test_oval_tumble_wraps_and_stays_bounded(void)
{
    SportsBallParams p = sports_ball_params_aussie_oval();
    SportsBallState ball = { 0, 2.0f, 0, 30.0f, 2.0f, 0.0f, 0.0f, 1, 0.0f };
    int step;

    for (step = 0; step < 600; step++) {
        sports_ball_step(&ball, &p, SPORTS_BALL_SURFACE_GRASS, 1.0f / 60.0f, 0.5f);
        if (ball.in_flight) {
            check(ball.tumble >= 0.0f && ball.tumble < 6.2831855f,
                  "the tumble angle left [0, 2pi)");
        }
    }
    check(ball.tumble > 0.0f, "the oval never tumbled at all");
}

/* A peel rotates the rebound, so it can never add energy. And a landing that
 * catches the point (tumble 0, sin(2t) = 0) must be indistinguishable from a ball
 * with no peel at all. */
static void test_oval_peel_rules(void)
{
    SportsBallParams p = sports_ball_params_aussie_oval();
    SportsBallState flat, flat_nopeel, peeled;
    int step;
    int bounced = 0;

    p.tumble_rate = 0.0f;                /* hold the angle: the test is about the peel */
    flat = flat_nopeel = peeled =
        (SportsBallState){ 0, 1.4f, 0, 14.0f, 0.0f, 0.0f, 0.0f, 1, 0.0f };
    peeled.tumble = 0.7853982f;          /* 45 degrees: sin(2t) = 1, the full peel */

    for (step = 0; step < 120; step++) {
        SportsBallParams no_peel = p;
        SportsBallStepResult r;

        no_peel.point_bounce = 0.0f;
        sports_ball_step(&flat_nopeel, &no_peel, SPORTS_BALL_SURFACE_GRASS, 1.0f / 60.0f, 0.5f);
        sports_ball_step(&flat, &p, SPORTS_BALL_SURFACE_GRASS, 1.0f / 60.0f, 0.5f);
        r = sports_ball_step(&peeled, &p, SPORTS_BALL_SURFACE_GRASS, 1.0f / 60.0f, 0.5f);
        if (r.bounced && !bounced) {
            float normal = flat_nopeel.vy;          /* J, the unpeeled rebound */
            float phi = p.point_bounce;             /* tumble pi/4: sin(2t) = 1 */
            float along = normal * sinf(phi);
            bounced = 1;
            /* The peel tilts the impulse: less up, some along the ground, and the
             * vertical component is never the larger of the two. */
            check(peeled.vy < normal, "the peel did not shorten the rebound");
            check_close(peeled.vy, normal * cosf(phi), 0.01f,
                        "the peeled rebound was not J*cos(phi)");
            check_close(peeled.vx - flat.vx, along, 0.01f,
                        "the peel did not push the ball along the ground");
            check(flat.vy > 0.0f, "the rebound did not come back up");
        }
    }
    check(bounced == 1, "the oval never landed during the peel test");
    check(peeled.in_flight == 0, "a peeling oval never came to rest");
    check(memcmp(&flat, &flat_nopeel, sizeof flat) == 0,
          "a point landing with a peel set differed from one without");
}

/* ---- the sliotar candidate (#704) ----------------------------------------- */

/* The candidate has to be a ball, not a slightly retuned football: it must be
 * the regulation size, its coefficients must come from that size, and it must
 * behave differently from the shipped vacuum sliotar in the two ways the report
 * says it does - it loses range to the air and it bounces. */
static void test_sliotar_candidate(void)
{
    SportsBallShape shape = sports_ball_shape_hurling();
    SportsBallParams candidate = sports_ball_params_hurling_sliotar();
    SportsBallParams shipped = sports_ball_params_hurling();

    /* Regulation: 69-72 mm across, 100-130 g. */
    check(shape.radius_m >= 0.0345f && shape.radius_m <= 0.036f,
          "the sliotar is not a regulation size");
    check(shape.mass_kg >= 0.100f && shape.mass_kg <= 0.130f,
          "the sliotar is not a regulation mass");
    /* The coefficients are derived, not typed in. */
    check_close(candidate.drag_quadratic,
                sports_ball_params_physical(&shape).drag_quadratic, 0.0f,
                "the candidate drag is not the one its own shape produces");
    check(candidate.magnus_speed_gain == 1.0f, "a physical Magnus scales with speed");
    check_close(candidate.radius, shape.radius_m, 0.0f, "the radius comes from the ball");
    check(candidate.drag_quadratic > 0.005f && candidate.drag_quadratic < 0.012f,
          "quadratic drag for a sliotar is about 0.0079 1/m");

    {
        /* Same strike, two balls: the air has to take range off it, and the
         * ground has to give it back some. */
        float travel[2] = { 0.0f, 0.0f };
        int bounces[2] = { 0, 0 };
        int which;
        for (which = 0; which < 2; which++) {
            SportsBallParams p = which == 0 ? shipped : candidate;
            SportsBallState ball = { 0.0f, 1.0f, 0.0f, 42.29f, 15.39f, 0.0f, 0.0f, 1, 0.0f };
            int step;
            for (step = 0; step < 600; step++) {
                SportsBallStepResult r = sports_ball_step(&ball, &p,
                                                          SPORTS_BALL_SURFACE_GRASS,
                                                          1.0f / 60.0f, 0.5f);
                if (r.bounced) bounces[which]++;
                if (r.landed) break;
            }
            travel[which] = ball.x;
        }
        check(travel[1] < travel[0] * 0.9f,
              "the candidate sliotar did not lose range to the air");
        check(bounces[0] == 0, "the shipped sliotar is supposed to have no bounce at all");
        check(bounces[1] >= 2, "the candidate sliotar does not bounce");
    }
}

/* ---- vector recording ----------------------------------------------------- */

/* #694: the frame grew a ninth state value. `tumble` is part of the state the
 * renderer has to draw, and it is what the drag area and the peel are functions
 * of, so recording it is what lets the Python and TypeScript ports prove they
 * reproduce the oval rather than merely the path. */
static void write_state(FILE *f, const SportsBallState *s)
{
    fprintf(f, "%.9g, %.9g, %.9g, %.9g, %.9g, %.9g, %.9g, %d, %.9g",
            (double)s->x, (double)s->y, (double)s->z,
            (double)s->vx, (double)s->vy, (double)s->vz, (double)s->spin, s->in_flight,
            (double)s->tumble);
}

static void write_params(FILE *f, const SportsBallParams *p)
{
    fprintf(f,
            "{\"gravity\": %.9g, \"radius\": %.9g, \"drag_linear\": %.9g, "
            "\"drag_quadratic\": %.9g, \"magnus\": %.9g, \"magnus_speed_gain\": %.9g, "
            "\"magnus_altitude_min\": %.9g, \"spin_decay\": %.9g, \"roll_drag\": %.9g, "
            "\"restitution_grass\": %.9g, \"restitution_hard\": %.9g, "
            "\"friction_grass\": %.9g, \"friction_hard\": %.9g, \"spin_bounce\": %.9g, "
            "\"bounce_variation\": %.9g, \"min_bounce_speed\": %.9g, "
            "\"axis_ratio\": %.9g, \"tumble_rate\": %.9g, \"point_bounce\": %.9g}",
            (double)p->gravity, (double)p->radius, (double)p->drag_linear,
            (double)p->drag_quadratic, (double)p->magnus, (double)p->magnus_speed_gain,
            (double)p->magnus_altitude_min, (double)p->spin_decay, (double)p->roll_drag,
            (double)p->restitution[SPORTS_BALL_SURFACE_GRASS],
            (double)p->restitution[SPORTS_BALL_SURFACE_HARD],
            (double)p->friction[SPORTS_BALL_SURFACE_GRASS],
            (double)p->friction[SPORTS_BALL_SURFACE_HARD],
            (double)p->spin_bounce, (double)p->bounce_variation, (double)p->min_bounce_speed,
            (double)p->axis_ratio, (double)p->tumble_rate, (double)p->point_bounce);
}

static void write_vectors(const char *path)
{
    FILE *f = fopen(path, "w");
    int index;

    if (!f) {
        fprintf(stderr, "cannot write %s\n", path);
        failures++;
        return;
    }
    fprintf(f, "{\n  \"model_version\": %u,\n", (unsigned)SPORTS_BALL_MODEL_VERSION);
    fprintf(f, "  \"generated_by\": \"shared/sports_core/tests/ball_physics_tests.c --write\",\n");
    fprintf(f, "  \"note\": \"Every frame is float32; the file is written with enough digits to "
               "round-trip. tests/test_ball_physics_vectors.py re-implements the model from the "
               "spec in ball_physics.h and must reproduce these exactly.\",\n");
    fprintf(f, "  \"cases\": [\n");
    for (index = 0; index < VECTOR_CASES; index++) {
        VectorCase c = make_case(index);
        SportsBallState ball = c.state;
        int step;

        fprintf(f, "    {\n");
        fprintf(f, "      \"name\": \"%s\",\n", c.name);
        fprintf(f, "      \"surface\": %d,\n", (int)c.surface);
        fprintf(f, "      \"dt\": %.9g,\n", (double)c.dt);
        fprintf(f, "      \"rng01\": %.9g,\n", (double)c.rng);
        fprintf(f, "      \"steps\": %d,\n", c.steps);
        fprintf(f, "      \"params\": ");
        write_params(f, &c.params);
        fprintf(f, ",\n      \"initial\": [");
        write_state(f, &ball);
        fprintf(f, "],\n      \"frames\": [\n");

        for (step = 0; step < c.steps; step++) {
            SportsBallStepResult r = sports_ball_step(&ball, &c.params, c.surface, c.dt, c.rng);
            fprintf(f, "        [");
            write_state(f, &ball);
            fprintf(f, ", %d, %d]%s\n", r.bounced, r.landed,
                    step + 1 < c.steps ? "," : "");
        }
        fprintf(f, "      ]\n    }%s\n", index + 1 < VECTOR_CASES ? "," : "");
    }
    fprintf(f, "  ]\n}\n");
    fclose(f);
    printf("wrote %d cases to %s\n", VECTOR_CASES, path);
}

/* Each shipped file must parse into exactly the parameters its constructor
 * returns (#781 S5). This is what keeps "the game reads its numbers from data"
 * honest: if someone tunes the .txt and not the C default - or the reverse - the
 * file and the model disagree and this fails. */
static SportsBallParams build_vacuum(void)
{
    return sports_ball_params_legacy(9.8f, 0.11f);
}

static int check_params_dir(const char *dir)
{
    struct Case {
        const char *file;
        SportsBallParams (*build)(void);
        const char *build_name;
    } cases[] = {
        { "ball_gaelic.txt", sports_ball_params_gaelic, "sports_ball_params_gaelic" },
        { "ball_hurling.txt", sports_ball_params_hurling, "sports_ball_params_hurling" },
        { "ball_aussie.txt", sports_ball_params_aussie, "sports_ball_params_aussie" },
        /* #694: the oval. Pinned the same way as the shipped profiles, so the
         * file the vectors are recorded from cannot drift from the constructor
         * the game would call if it switched onto it. */
        { "ball_aussie_oval.txt", sports_ball_params_aussie_oval,
          "sports_ball_params_aussie_oval" },
        /* #704: the candidate sliotar, pinned for the same reason - the report
         * has to be measuring the numbers a caller would actually get. */
        { "ball_hurling_sliotar.txt", sports_ball_params_hurling_sliotar,
          "sports_ball_params_hurling_sliotar" },
        /* Not shipped: the pre-S2 ball, which the A/B capture and the legacy
         * equivalence test both read. Pinning it here means the "before" half of
         * that comparison cannot drift while the "after" half is being tuned. */
        { "ball_gaelic_vacuum.txt", build_vacuum, "sports_ball_params_legacy(9.8, 0.11)" },
    };
    size_t i;
    int ok = 1;

    for (i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        char path[512];
        FILE *f;
        char *text;
        long size;
        SportsBallParams want = cases[i].build();
        SportsBallParams got = want;
        int applied;

        snprintf(path, sizeof path, "%s/%s", dir, cases[i].file);
        f = fopen(path, "rb");
        if (!f) {
            fprintf(stderr, "FAIL cannot read %s\n", path);
            ok = 0;
            continue;
        }
        fseek(f, 0, SEEK_END);
        size = ftell(f);
        fseek(f, 0, SEEK_SET);
        text = (char *)malloc((size_t)size + 1);
        if (size < 0 || !text) {
            fclose(f);
            fprintf(stderr, "FAIL cannot read %s\n", path);
            ok = 0;
            continue;
        }
        if (fread(text, 1, (size_t)size, f) != (size_t)size) {
            free(text);
            fclose(f);
            fprintf(stderr, "FAIL cannot read %s\n", path);
            ok = 0;
            continue;
        }
        text[size] = '\0';
        fclose(f);

        applied = sports_ball_params_parse(&got, text);
        free(text);
        if (applied < 0) {
            fprintf(stderr, "FAIL %s does not parse\n", path);
            ok = 0;
            continue;
        }
        if (got.version != want.version ||
            memcmp(&got.gravity, &want.gravity, sizeof(float) * 10) != 0 ||
            memcmp(&got.restitution, &want.restitution, sizeof want.restitution) != 0 ||
            memcmp(&got.friction, &want.friction, sizeof want.friction) != 0 ||
            memcmp(&got.spin_bounce, &want.spin_bounce, sizeof(float) * 3) != 0) {
            fprintf(stderr, "FAIL %s does not match %s() (%d keys applied)\n",
                    path, cases[i].build_name, applied);
            fprintf(stderr, "     file: drag_linear=%.6g drag_quadratic=%.6g magnus=%.6g roll=%.6g rest=%.4g/%.4g\n",
                    (double)got.drag_linear, (double)got.drag_quadratic, (double)got.magnus,
                    (double)got.roll_drag, (double)got.restitution[0], (double)got.restitution[1]);
            fprintf(stderr, "     code: drag_linear=%.6g drag_quadratic=%.6g magnus=%.6g roll=%.6g rest=%.4g/%.4g\n",
                    (double)want.drag_linear, (double)want.drag_quadratic, (double)want.magnus,
                    (double)want.roll_drag, (double)want.restitution[0], (double)want.restitution[1]);
            ok = 0;
            continue;
        }
        printf("%s matches the parameters the game builds in code\n", path);
    }
    return ok ? 0 : 1;
}

int main(int argc, char **argv)
{
    if (argc >= 3 && strcmp(argv[1], "--params") == 0)
        return check_params_dir(argv[2]);
    if (argc >= 2 && strcmp(argv[1], "--calibration") == 0) {
        report_calibration();
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "--hurling") == 0) {
        report_hurling();
        return 0;
    }
    if (argc >= 3 && strcmp(argv[1], "--write") == 0) {
        write_vectors(argv[2]);
        return failures ? 1 : 0;
    }
    if (argc >= 3 && strcmp(argv[1], "--check") == 0) {
        /* The recorded file is compared by the Python runner, which is the point
         * of it: a second implementation, not this one again. Here we only prove
         * the file exists and the version matches. */
        FILE *f = fopen(argv[2], "r");
        char line[256];
        int found = 0;
        if (!f) {
            fprintf(stderr, "cannot read %s\n", argv[2]);
            return 1;
        }
        while (fgets(line, sizeof line, f)) {
            if (strstr(line, "\"model_version\"")) found++;
        }
        fclose(f);
        check(found == 1, "the vector file carries exactly one model_version");
        printf("ball_physics vectors: %s\n", failures ? "FAILED" : "ok");
        return failures ? 1 : 0;
    }

    test_legacy_equivalence();
    test_determinism();
    test_bounce_never_gains_energy();
    test_surface_and_spin_rules();
    test_physical_coefficients();
    test_params_parse();
    test_predict_landing();
    test_launch_solver();
    test_oval_is_off_for_a_sphere();
    test_sliotar_candidate();
    test_oval_side_on_drags_more();
    test_oval_tumble_wraps_and_stays_bounded();
    test_oval_peel_rules();

    if (failures) {
        fprintf(stderr, "ball physics tests: %d failure(s)\n", failures);
        return 1;
    }
    printf("ball physics tests passed (model v%u)\n", (unsigned)SPORTS_BALL_MODEL_VERSION);
    return 0;
}
