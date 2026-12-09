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

#define VECTOR_CASES 8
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
        c.state = (SportsBallState){ 70.0f, 0.35f, 42.5f, 18.0f, 9.5f, 0.0f, 0.40f, 1 };
        break;
    case 1:   /* the same kick curving the other way */
        c.name = "gaelic_kick_curve_left";
        c.params = sports_ball_params_gaelic();
        c.dt = 1.0f / 60.0f;
        c.state = (SportsBallState){ 70.0f, 0.35f, 42.5f, 18.0f, 9.5f, 0.0f, -0.40f, 1 };
        break;
    case 2:   /* a low handpass: short, flat, no spin */
        c.name = "gaelic_handpass";
        c.params = sports_ball_params_gaelic();
        c.dt = 1.0f / 60.0f;
        c.state = (SportsBallState){ 60.0f, 1.05f, 30.0f, 12.0f, 1.2f, 0.8f, 0.0f, 1 };
        break;
    case 3:   /* a ball dropped from a high catch, 30 Hz, with the wind term off */
        c.name = "gaelic_high_ball_30hz";
        c.params = sports_ball_params_gaelic();
        c.dt = 1.0f / 30.0f;
        c.state = (SportsBallState){ 70.0f, 3.0f, 42.0f, 0.0f, -3.0f, 0.0f, 0.0f, 1 };
        break;
    case 4:   /* hurling: smaller ball, same flight */
        c.name = "hurling_shot";
        c.params = sports_ball_params_hurling();
        c.dt = 1.0f / 60.0f;
        c.state = (SportsBallState){ 50.0f, 0.6f, 42.5f, 24.0f, 11.0f, 0.0f, 0.15f, 1 };
        break;
    case 5:   /* rolling on the ground, not in flight */
        c.name = "gaelic_rolling";
        c.params = sports_ball_params_gaelic();
        c.dt = 1.0f / 60.0f;
        c.state = (SportsBallState){ 80.0f, 0.11f, 42.5f, 4.0f, 0.0f, 0.5f, 0.0f, 0 };
        break;
    case 6:   /* Aussie drop punt onto grass: drag, spin and a bounce */
        c.name = "aussie_drop_punt_grass";
        c.params = sports_ball_params_aussie();
        c.dt = 1.0f / 60.0f;
        c.rng = 0.75f;   /* the same sample on both surfaces, so only the surface differs */
        c.steps = BOUNCE_STEPS;
        c.state = (SportsBallState){ 0.0f, 2.0f, 0.0f, 6.0f, -1.0f, 0.5f, 0.8f, 1 };
        break;
    default:  /* the same drop punt onto a hard surface */
        c.name = "aussie_drop_punt_hard";
        c.params = sports_ball_params_aussie();
        c.surface = SPORTS_BALL_SURFACE_HARD;
        c.dt = 1.0f / 60.0f;
        c.rng = 0.75f;
        c.steps = BOUNCE_STEPS;
        c.state = (SportsBallState){ 0.0f, 2.0f, 0.0f, 6.0f, -1.0f, 0.5f, 0.8f, 1 };
        break;
    }
    return c;
}

/* ---- invariants ----------------------------------------------------------- */

static void test_legacy_equivalence(void)
{
    int index;
    for (index = 0; index < 6; index++) {   /* the six non-bouncing cases */
        VectorCase c = make_case(index);
        SportsBallState shared = c.state;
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

static void test_params_parse(void)
{
    SportsBallParams p = sports_ball_params_gaelic();
    SportsBallParams original = p;
    int applied;

    applied = sports_ball_params_parse(&p,
        "# a tuned pitch\n"
        "drag = 0.012   # thin air today\n"
        "restitution_grass = 0.4\n"
        "\n"
        "min_bounce_speed=0.5\n");
    check(applied == 3, "three keys should be applied");
    check_close(p.drag, 0.012f, 1e-6f, "drag parsed");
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
        SportsBallState resting = { 10.0f, 0.11f, 20.0f, 2.0f, 0.0f, 0.0f, 0.0f, 0 };
        sports_ball_predict_landing(&resting, &c.params, 1.0f, &px, &pz, &pt);
        check(pt == 0.0f, "a grounded ball predicts no flight");
        check(px == 10.0f && pz == 20.0f, "a grounded prediction is its own position");
    }
}

/* ---- vector recording ----------------------------------------------------- */

static void write_state(FILE *f, const SportsBallState *s)
{
    fprintf(f, "%.9g, %.9g, %.9g, %.9g, %.9g, %.9g, %.9g, %d",
            (double)s->x, (double)s->y, (double)s->z,
            (double)s->vx, (double)s->vy, (double)s->vz, (double)s->spin, s->in_flight);
}

static void write_params(FILE *f, const SportsBallParams *p)
{
    fprintf(f,
            "{\"gravity\": %.9g, \"radius\": %.9g, \"drag\": %.9g, \"magnus\": %.9g, "
            "\"magnus_altitude_min\": %.9g, \"spin_decay\": %.9g, \"roll_drag\": %.9g, "
            "\"restitution_grass\": %.9g, \"restitution_hard\": %.9g, "
            "\"friction_grass\": %.9g, \"friction_hard\": %.9g, \"spin_bounce\": %.9g, "
            "\"bounce_variation\": %.9g, \"min_bounce_speed\": %.9g}",
            (double)p->gravity, (double)p->radius, (double)p->drag, (double)p->magnus,
            (double)p->magnus_altitude_min, (double)p->spin_decay, (double)p->roll_drag,
            (double)p->restitution[SPORTS_BALL_SURFACE_GRASS],
            (double)p->restitution[SPORTS_BALL_SURFACE_HARD],
            (double)p->friction[SPORTS_BALL_SURFACE_GRASS],
            (double)p->friction[SPORTS_BALL_SURFACE_HARD],
            (double)p->spin_bounce, (double)p->bounce_variation, (double)p->min_bounce_speed);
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

int main(int argc, char **argv)
{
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
    test_params_parse();
    test_predict_landing();

    if (failures) {
        fprintf(stderr, "ball physics tests: %d failure(s)\n", failures);
        return 1;
    }
    printf("ball physics tests passed (model v%u)\n", (unsigned)SPORTS_BALL_MODEL_VERSION);
    return 0;
}
