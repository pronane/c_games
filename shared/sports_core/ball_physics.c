#include "ball_physics.h"
#include "portable_math.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* 2*pi, as a float: the tumble wrap subtracts this rather than calling fmod so
 * that the C, Python and TypeScript ports wrap identically. */
#define SPORTS_BALL_TURN 6.28318530717958647692f

/* #781: the model is specified in ball_physics.h. Keep the statements below in
 * the documented order - the golden vectors and the Python port in
 * tests/test_ball_physics_vectors.py depend on the arithmetic, not just on the
 * result being "about right". */

SportsBallParams sports_ball_params_legacy(float gravity, float radius)
{
    SportsBallParams p;
    int s;

    memset(&p, 0, sizeof p);
    p.version = SPORTS_BALL_MODEL_VERSION;
    p.gravity = gravity;
    p.radius = radius;
    p.drag_linear = 0.0f;
    p.drag_quadratic = 0.0f;
    p.magnus = 6.0f;                 /* the shipped `curve * 6.0f` */
    p.magnus_speed_gain = 0.0f;      /* the shipped term is a constant accel */
    p.magnus_altitude_min = 0.0f;    /* no altitude gate in the shipped flight */
    p.spin_decay = 0.35f;
    p.roll_drag = 1.8f;
    for (s = 0; s < SPORTS_BALL_SURFACE_COUNT; s++) {
        p.restitution[s] = 0.0f;     /* shipped behaviour: land and roll */
        p.friction[s] = 1.0f;
    }
    p.spin_bounce = 1.0f;
    p.bounce_variation = 0.0f;
    p.min_bounce_speed = 0.0f;
    /* A round ball: no orientation, so the oval rules cost nothing and the
     * arithmetic is the pre-#694 arithmetic. */
    p.axis_ratio = 1.0f;
    p.tumble_rate = 0.0f;
    p.point_bounce = 0.0f;
    return p;
}

SportsBallParams sports_ball_params_gaelic(void)
{
    /* Round size-5 ball, 22 cm diameter, kicked through air onto grass.
     *
     * #781 S2, decided 2026-11-29: the shipped ball has real air (Cd 0.20) and a
     * bounce. Gravity is the shared rules constant (GAA_BALL_GRAVITY is 9.8, not
     * 9.81), and everything not overridden here is still the legacy behaviour.
     *
     * The vacuum ball this replaced is kept as params/ball_gaelic_vacuum.txt:
     * test_legacy_equivalence proves the shared step reproduces the old closed
     * form with those parameters, which is a different claim from "the shipped
     * ball is the old one" and is deliberately no longer the same test.
     *
     * Cd 0.20 rather than 0.25 because a size-5 ball's drag coefficient falls
     * from about 0.25 below 12 m/s towards 0.15 at 25 m/s, so 0.20 is the middle
     * of the range a kicked ball actually sees. The bounce values are the ones
     * S2 calibrated, bar the grass ones, set again on 2026-12-29 from FIFA's rating
     * of natural pitches: a ball dropped from 2 m should come back 0.60 to 1.00 m
     * (0.5 gave 0.50, 0.58 gives 0.67), and one let go down the test ramp should
     * roll 4 to 10 m (1.8 gave under 2, 0.8 gives 4). 0.65 on hard ground, friction 0.7, 0.7 of the spin kept through contact, and
     * min_bounce_speed 0.6 so a rolling ball never starts hopping. bounce_variation
     * stays 0: variation draws from the game RNG, and bounces stay deterministic
     * until that is a decision of its own. */
    SportsBallParams p = sports_ball_params_legacy(9.8f, 0.11f);

    p.drag_quadratic = 0.0105832f;
    p.roll_drag = 0.8f;
    p.restitution[SPORTS_BALL_SURFACE_GRASS] = 0.58f;
    p.restitution[SPORTS_BALL_SURFACE_HARD] = 0.65f;
    p.friction[SPORTS_BALL_SURFACE_GRASS] = 0.7f;
    p.friction[SPORTS_BALL_SURFACE_HARD] = 0.86f;
    p.spin_bounce = 0.7f;
    p.min_bounce_speed = 0.6f;
    return p;
}

SportsBallParams sports_ball_params_hurling(void)
{
    /* Sliotar: regulation diameter is about 7.3 cm, same gravity as the football. */
    SportsBallParams p = sports_ball_params_legacy(9.8f, 0.0365f);
    return p;
}

SportsBallShape sports_ball_shape_hurling(void)
{
    /* The sliotar, with the numbers a law or a measurement gives rather than a
     * feel knob. Regulation: 69-72 mm across and 100-130 g, so 72 mm and 110 g
     * is a real ball, at the big end of both ranges (#704).
     *
     * Cd 0.35: a sliotar is a sphere with a prominent raised seam, which trips
     * the boundary layer earlier than a smooth ball's Re of about 3.7 x 10^5. At
     * the 40-70 m/s a struck sliotar sees (Re 1.9-3.4 x 10^5) it therefore sits
     * at and just past transition, where a seamed ball measures about 0.35
     * rather than the 0.5 of a smooth subcritical sphere. That is an estimate
     * from the seam's effect, not a wind-tunnel number for this ball; the
     * `--hurling` report is what it has to be judged against.
     *
     * Lift slope 0.22 is the usual sphere value; the seam sets the axis, and the
     * model only needs the magnitude. */
    SportsBallShape shape;
    shape.mass_kg = 0.110f;
    shape.radius_m = 0.036f;
    shape.drag_coefficient = 0.35f;
    shape.lift_slope = 0.22f;
    shape.air_density = 1.225f;
    return shape;
}

SportsBallParams sports_ball_params_hurling_sliotar(void)
{
    /* #704: the sliotar as a physical ball rather than a small football. The
     * coefficients come from `sports_ball_shape_hurling()`, so a change of ball
     * is a change of dimensions and mass, not of magic constants.
     *
     * This is a *candidate*: nothing in the game reads it yet, and it is pinned
     * to params/ball_hurling_sliotar.txt so the file the harness measures is the
     * same set of numbers. The bounce values are the first estimate the report
     * exists to test - e 0.45 on turf (a sliotar sits down faster than a
     * football), 0.6 off the hard standing, 0.7 of the spin kept, min bounce 0.5,
     * and a shorter roll decay than the football's 1.8 because a smaller ball
     * loses less to rolling resistance. */
    SportsBallShape shape = sports_ball_shape_hurling();
    SportsBallParams p = sports_ball_params_physical(&shape);

    p.restitution[SPORTS_BALL_SURFACE_GRASS] = 0.45f;
    p.restitution[SPORTS_BALL_SURFACE_HARD] = 0.60f;
    p.friction[SPORTS_BALL_SURFACE_GRASS] = 0.7f;
    p.friction[SPORTS_BALL_SURFACE_HARD] = 0.85f;
    p.spin_bounce = 0.7f;
    p.min_bounce_speed = 0.5f;
    p.roll_drag = 1.6f;
    p.bounce_variation = 0.0f;
    return p;
}

SportsBallParams sports_ball_params_aussie(void)
{
    /* Oval Sherrin, expressed in this parameter set from the TS model that
     * shipped in aussies_rules_3d/src/sim/ball.ts: its `AIR_DRAG * speed` term
     * reduces to linear drag, so that is what the number becomes here; spin 1.4
     * becomes `magnus`, restitution
     * 0.52 with a +/-15% variation, ground friction 0.8, roll decay 1.4. These
     * numbers are a target for the port, not a claim that the feel is already
     * identical - that is S3. */
    SportsBallParams p;
    int s;

    memset(&p, 0, sizeof p);
    p.version = SPORTS_BALL_MODEL_VERSION;
    p.gravity = 9.81f;
    p.radius = 0.15f;
    p.drag_linear = 0.06f;
    p.magnus = 1.4f;
    p.magnus_altitude_min = 0.0f;
    p.spin_decay = 0.35f;
    p.roll_drag = 1.4f;
    for (s = 0; s < SPORTS_BALL_SURFACE_COUNT; s++) {
        p.restitution[s] = 0.52f;
        p.friction[s] = 0.8f;
    }
    p.restitution[SPORTS_BALL_SURFACE_HARD] = 0.62f;
    p.friction[SPORTS_BALL_SURFACE_HARD] = 0.86f;
    p.spin_bounce = 0.6f;
    p.bounce_variation = 0.15f;
    p.min_bounce_speed = 0.6f;
    return p;
}

SportsBallParams sports_ball_params_aussie_oval(void)
{
    /* #694: the oval, with the measurements the law can be traced to.
     *
     * A Sherrin is about 280 mm along its long axis and 175 mm across the short
     * one, so the short semi-axis - the height it rests at, and the `radius` the
     * ground contact solves against - is 0.0875 m, and the long:short ratio is
     * 1.60. That is a real change from the `ball_aussie.txt` sphere (radius 0.15,
     * which is close to the *long* semi-axis of a 30 cm ball), which is exactly
     * why this is a separate profile: the game's ball profile is pinned by
     * tests, and switching the shipped game onto real dimensions moves every
     * bounce height, so it needs a capture rather than a commit that "looks
     * right". The drag, restitutions, friction and spin numbers stay the aussie
     * ones, because those were fitted to the TS model that shipped.
     *
     * tumble_rate 1.4 rad/m is one revolution per 4.5 m of travel: a drop punt
     * leaves the boot at roughly 200-400 rpm, and at the 15-25 m/s a punt flies
     * that is one turn every 3-6 m. Point bounce 0.30 rad (17 degrees) is the
     * peel of a landing that catches a shoulder instead of the point. */
    SportsBallParams p = sports_ball_params_aussie();

    p.radius = 0.0875f;
    p.axis_ratio = 1.6f;
    p.tumble_rate = 1.4f;
    p.point_bounce = 0.30f;
    return p;
}

SportsBallShape sports_ball_shape_gaelic(void)
{
    SportsBallShape shape;
    shape.mass_kg = 0.44f;
    shape.radius_m = 0.11f;
    shape.drag_coefficient = 0.25f;
    shape.lift_slope = 0.25f;
    shape.air_density = 1.225f;
    return shape;
}

SportsBallParams sports_ball_params_physical(const SportsBallShape *shape)
{
    SportsBallParams p;
    float area, mass;

    if (!shape || !(shape->mass_kg > 0.0f) || !(shape->radius_m > 0.0f)) {
        return sports_ball_params_gaelic();
    }
    p = sports_ball_params_gaelic();
    mass = shape->mass_kg;
    area = 3.14159265358979f * shape->radius_m * shape->radius_m;
    p.radius = shape->radius_m;
    p.drag_linear = 0.0f;
    p.drag_quadratic = 0.5f * shape->air_density * shape->drag_coefficient * area / mass;
    p.magnus = 0.5f * shape->air_density * area * shape->radius_m * shape->lift_slope / mass;
    p.magnus_speed_gain = 1.0f;
    return p;
}

SportsBallStepResult sports_ball_step(SportsBallState *ball, const SportsBallParams *params,
                                      SportsBallSurface surface, float dt, float rng01)
{
    SportsBallStepResult result;
    float prev_x, prev_z, prev_vx, prev_vz;
    float restitution;
    float area = 1.0f;      /* oval frontal area fraction; 1 for a sphere */

    result.bounced = 0;
    result.landed = 0;
    result.surface = (int)surface;

    if (!ball || !params || !(dt > 1e-6f)) return result;
    if (surface < 0 || surface >= SPORTS_BALL_SURFACE_COUNT) surface = SPORTS_BALL_SURFACE_GRASS;
    result.surface = (int)surface;
    restitution = params->restitution[surface];

    prev_x = ball->x;
    prev_z = ball->z;
    prev_vx = ball->vx;
    prev_vz = ball->vz;

    /* 1a. Orientation, only for an oval that is flying. A sphere has no
     * orientation: skipping this keeps the pre-#694 arithmetic exact, which the
     * recorded vectors depend on. The tumble advances with distance, and the
     * wrap is a subtraction rather than fmod so C, Python and TypeScript agree
     * to the last bit. */
    if (params->axis_ratio > 1.0f && ball->in_flight) {
        float hs = sqrtf(ball->vx * ball->vx + ball->vz * ball->vz);
        float sn, cs;
        ball->tumble += params->tumble_rate * hs * dt;
        while (ball->tumble >= SPORTS_BALL_TURN) ball->tumble -= SPORTS_BALL_TURN;
        while (ball->tumble < 0.0f) ball->tumble += SPORTS_BALL_TURN;
        sn = am_sinf(ball->tumble); /* #989 portable kernel */
        cs = am_cosf(ball->tumble);
        area = sqrtf(cs * cs + params->axis_ratio * params->axis_ratio * sn * sn);
    }

    /* 2. Magnus: spin curves the flight about the vertical. */
    if (ball->in_flight && params->magnus != 0.0f && fabsf(ball->spin) > 0.001f &&
        ball->y >= params->magnus_altitude_min) {
        float hs = sqrtf(ball->vx * ball->vx + ball->vz * ball->vz);
        if (hs > 0.001f) {
            float accel = ball->spin * params->magnus;
            if (params->magnus_speed_gain > 0.0f) {
                float speed = sqrtf(ball->vx * ball->vx + ball->vy * ball->vy +
                                    ball->vz * ball->vz);
                accel *= speed;
            }
            ball->vx += -prev_vz / hs * accel * dt;
            ball->vz += prev_vx / hs * accel * dt;
            ball->spin *= fmaxf(0.0f, 1.0f - params->spin_decay * dt);
        }
    }

    /* 3. Drag: linear first, then quadratic, each only when its coefficient is
     * positive so the shipped (no-drag) arithmetic is untouched. */
    if (ball->in_flight && params->drag_linear > 0.0f) {
        float k = params->drag_linear * dt;
        ball->vx -= ball->vx * k;
        ball->vy -= ball->vy * k;
        ball->vz -= ball->vz * k;
    }
    if (ball->in_flight && params->drag_quadratic > 0.0f) {
        float speed = sqrtf(ball->vx * ball->vx + ball->vy * ball->vy + ball->vz * ball->vz);
        if (speed > 1e-6f) {
            /* area is exactly 1.0f for a sphere, and x*1.0f is x, so this line is
             * the pre-#694 line for every ball that was already round. */
            float k = params->drag_quadratic * area * speed * dt;
            ball->vx -= ball->vx * k;
            ball->vy -= ball->vy * k;
            ball->vz -= ball->vz * k;
        }
    }

    /* 4. Horizontal integration with the average velocity. */
    ball->x += (prev_vx + ball->vx) * 0.5f * dt;
    ball->z += (prev_vz + ball->vz) * 0.5f * dt;

    if (ball->in_flight) {
        /* 5. Vertical integration. */
        float next_y = ball->y + ball->vy * dt - 0.5f * params->gravity * dt * dt;
        if (next_y <= params->radius) {
            /* 6. Ground contact inside this step. */
            float disc = ball->vy * ball->vy +
                         2.0f * params->gravity * fmaxf(ball->y - params->radius, 0.0f);
            float t_land = (ball->vy + sqrtf(disc)) / params->gravity;
            float t_roll, drag_roll, roll_factor, ax, az, vy_impact;

            if (t_land < 0.0f) t_land = 0.0f;
            if (t_land > dt) t_land = dt;
            t_roll = dt - t_land;
            drag_roll = fmaxf(0.0f, 1.0f - params->roll_drag * t_roll);
            roll_factor = t_roll * (1.0f + drag_roll) * 0.5f;
            ax = (ball->vx - prev_vx) / dt;
            az = (ball->vz - prev_vz) / dt;
            ball->x = prev_x + prev_vx * t_land + 0.5f * ax * t_land * t_land +
                      ball->vx * roll_factor;
            ball->z = prev_z + prev_vz * t_land + 0.5f * az * t_land * t_land +
                      ball->vz * roll_factor;
            vy_impact = ball->vy - params->gravity * t_land;

            /* 7. Bounce, or end the flight. */
            if (restitution > 0.0f && fabsf(vy_impact) >= params->min_bounce_speed) {
                float e = restitution;
                if (params->bounce_variation > 0.0f) {
                    float u = rng01 < 0.0f ? 0.0f : (rng01 > 1.0f ? 1.0f : rng01);
                    e = restitution * (1.0f + params->bounce_variation * (2.0f * u - 1.0f));
                }
                if (e < 0.0f) e = 0.0f;
                if (e > 0.98f) e = 0.98f;      /* never gain energy on a bounce */
                ball->vy = -vy_impact * e;
                ball->vx *= params->friction[surface];
                ball->vz *= params->friction[surface];
                ball->spin *= params->spin_bounce;
                /* An oval that lands off its point peels: the ground's impulse
                 * is tilted by phi, so part of it goes along the ground instead
                 * of all of it up - the ball kicks on or checks back depending
                 * on which end caught it. phi is zero at a flat landing and
                 * nose-first, so a sphere is untouched. */
                if (params->axis_ratio > 1.0f && params->point_bounce != 0.0f) {
                    float hs = sqrtf(ball->vx * ball->vx + ball->vz * ball->vz);
                    if (hs > 1e-3f) {
                        float phi = params->point_bounce * am_sinf(2.0f * ball->tumble);
                        float rebound = ball->vy;          /* the unpeeled normal impulse */
                        float along = rebound * am_sinf(phi);
                        ball->vy = rebound * am_cosf(phi);
                        ball->vx += along * (ball->vx / hs);
                        ball->vz += along * (ball->vz / hs);
                    }
                }
                ball->y = params->radius;
                ball->in_flight = 1;
                result.bounced = 1;
            } else {
                ball->vx *= drag_roll;
                ball->vz *= drag_roll;
                ball->y = params->radius;
                ball->vy = 0.0f;
                ball->spin = 0.0f;
                ball->in_flight = 0;
                result.landed = 1;
            }
        } else {
            ball->y = next_y;
            ball->vy -= params->gravity * dt;
        }
    } else {
        /* 8. Rolling on the ground. */
        float drag = fmaxf(0.0f, 1.0f - params->roll_drag * dt);
        ball->vx *= drag;
        ball->vz *= drag;
    }

    return result;
}

void sports_ball_predict_landing(const SportsBallState *ball, const SportsBallParams *params,
                                 float target_y, float *out_x, float *out_z, float *out_t)
{
    float t = 0.0f;

    if (!ball || !params) return;
    if (ball->in_flight) {
        float disc = ball->vy * ball->vy + 2.0f * params->gravity * (ball->y - target_y);
        if (disc > 0.0f) {
            t = (ball->vy + sqrtf(disc)) / params->gravity;
            if (t < 0.0f) t = 0.0f;
        }
    }
    if (out_x) *out_x = ball->x + ball->vx * t;
    if (out_z) *out_z = ball->z + ball->vz * t;
    if (out_t) *out_t = t;
}

/* ---- the shot solver ------------------------------------------------------ */

#define SHOT_STEP  (1.0f / 120.0f)   /* fixed: the solve has to be deterministic */

/* Height the ball has when its horizontal travel reaches `distance`, for a given
 * vertical launch. Returns -1.0f if it lands (or bounces) before getting there -
 * a shot that touches the deck short of the target cannot cross it in the air. */
static float height_at_distance(const SportsBallParams *params, float horizontal_speed,
                                float vy, float from_height, float distance,
                                SportsBallSurface surface)
{
    SportsBallState ball;
    float prev_x = 0.0f, prev_y = from_height;
    int step;

    memset(&ball, 0, sizeof ball);
    ball.x = 0.0f;
    ball.y = from_height;
    ball.vx = horizontal_speed;
    ball.vy = vy;
    ball.in_flight = 1;

    for (step = 0; step < 4096; step++) {
        SportsBallStepResult r = sports_ball_step(&ball, params, surface, SHOT_STEP, 0.5f);
        if (r.bounced || r.landed) {
            /* Below the deck before reaching the target: report the height it
             * actually had on the way past, so the bisection still sees a
             * monotone function instead of a hole. */
            if (ball.x >= distance && ball.x > prev_x) {
                float f = (distance - prev_x) / (ball.x - prev_x);
                return prev_y + f * (ball.y - prev_y);
            }
            return -1.0f;
        }
        if (ball.x >= distance) {
            float f = ball.x > prev_x ? (distance - prev_x) / (ball.x - prev_x) : 1.0f;
            return prev_y + f * (ball.y - prev_y);
        }
        prev_x = ball.x;
        prev_y = ball.y;
        if (ball.x > distance + 4.0f) break;
    }
    return -1.0f;
}

float sports_ball_launch_speed_for(const SportsBallParams *params, float distance,
                                   float horizontal_speed, float from_height,
                                   float cross_height, SportsBallSurface surface)
{
    float lo = 0.0f, hi, guess;
    int i;

    if (!params || distance <= 0.0f || horizontal_speed <= 0.1f) return 0.0f;

    /* The vacuum answer is the initial bracket, and it is always too low once
     * there is drag: the ball has to be lofted harder to travel the same way. */
    guess = (cross_height - from_height + 0.5f * params->gravity *
             (distance / horizontal_speed) * (distance / horizontal_speed)) /
            (distance / horizontal_speed);
    if (guess < 0.0f) guess = 0.0f;
    /* The answer is always above the vacuum loft and, at the drag coefficients a
     * ball is played with, within about a third of it. Start there and widen
     * only if that bracket turns out to be wrong, so the usual call costs a
     * dozen trials rather than a search. */
    lo = guess;
    hi = guess * 1.6f + 1.0f;
    for (i = 0; i < 10; i++) {
        if (height_at_distance(params, horizontal_speed, hi, from_height, distance,
                               surface) >= cross_height) break;
        hi = hi * 1.5f + 1.0f;
    }
    if (i == 10) return 0.0f;   /* no launch at this speed reaches the target */

    for (i = 0; i < 12; i++) {
        float mid = 0.5f * (lo + hi);
        float h = height_at_distance(params, horizontal_speed, mid, from_height,
                                     distance, surface);
        if (h < cross_height) lo = mid; else hi = mid;
    }
    return hi;
}

static int ball_params_apply_key(SportsBallParams *p, const char *key, float value)
{
    struct Entry { const char *name; float *slot; };
    struct Entry entries[] = {
        { "gravity", &p->gravity },
        { "radius", &p->radius },
        { "drag_linear", &p->drag_linear },
        { "drag_quadratic", &p->drag_quadratic },
        { "magnus", &p->magnus },
        { "magnus_altitude_min", &p->magnus_altitude_min },
        { "magnus_speed_gain", &p->magnus_speed_gain },
        { "spin_decay", &p->spin_decay },
        { "roll_drag", &p->roll_drag },
        { "restitution_grass", &p->restitution[SPORTS_BALL_SURFACE_GRASS] },
        { "restitution_hard", &p->restitution[SPORTS_BALL_SURFACE_HARD] },
        { "friction_grass", &p->friction[SPORTS_BALL_SURFACE_GRASS] },
        { "friction_hard", &p->friction[SPORTS_BALL_SURFACE_HARD] },
        { "spin_bounce", &p->spin_bounce },
        { "bounce_variation", &p->bounce_variation },
        { "min_bounce_speed", &p->min_bounce_speed },
        { "axis_ratio", &p->axis_ratio },
        { "tumble_rate", &p->tumble_rate },
        { "point_bounce", &p->point_bounce }
    };
    size_t i;

    for (i = 0; i < sizeof entries / sizeof entries[0]; i++) {
        if (strcmp(key, entries[i].name) == 0) {
            *entries[i].slot = value;
            return 1;
        }
    }
    return 0;
}

int sports_ball_params_parse(SportsBallParams *out, const char *text)
{
    SportsBallParams p;
    const char *cursor;
    int applied = 0;

    if (!out || !text) return -1;
    p = *out;

    cursor = text;
    while (*cursor) {
        const char *newline = strchr(cursor, '\n');
        const char *line_end = newline;
        const char *hash = strchr(cursor, '#');
        const char *eq;
        char key[40];
        char *value_end = NULL;
        float value;

        if (!line_end) line_end = cursor + strlen(cursor);
        if (hash && hash < line_end) line_end = hash;   /* trailing comment */

        eq = memchr(cursor, '=', (size_t)(line_end - cursor));
        if (eq) {
            const char *k = cursor;
            const char *k_end = eq;
            size_t key_len;
            while (k < k_end && (*k == ' ' || *k == '\t' || *k == '\r')) k++;
            while (k_end > k && (k_end[-1] == ' ' || k_end[-1] == '\t' || k_end[-1] == '\r')) k_end--;
            key_len = (size_t)(k_end - k);
            if (key_len == 0 || key_len >= sizeof key) return -1;
            memcpy(key, k, key_len);
            key[key_len] = '\0';

            value = strtof(eq + 1, &value_end);
            if (value_end == eq + 1) return -1;
            while (*value_end == ' ' || *value_end == '\t' || *value_end == '\r') value_end++;
            if (value_end != line_end) return -1;
            if (!isfinite(value)) return -1;
            if (!ball_params_apply_key(&p, key, value)) return -1; /* a typo, not a default */
            applied++;
        } else {
            const char *k = cursor;
            while (k < line_end && (*k == ' ' || *k == '\t' || *k == '\r')) k++;
            if (k != line_end) return -1;   /* a value with no key */
        }

        /* Advance past the real newline, not past the comment marker: clamping
         * line_end to a trailing comment must not decide where the next line starts. */
        cursor = newline ? newline + 1 : line_end;
    }

    p.version = SPORTS_BALL_MODEL_VERSION;
    *out = p;
    return applied;
}
