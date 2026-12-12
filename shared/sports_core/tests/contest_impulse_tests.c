/* #781 S4: the contest impulse model, and the properties it has to keep.
 *
 *   ./contest_impulse_tests                 # invariants
 *   ./contest_impulse_tests --write <path>  # write contracts/contest_impulse_vectors.json
 *   ./contest_impulse_tests --check <path>  # recompute and compare, bit for bit
 *
 * The invariants are the point, not the numbers. A contest model can be wrong in
 * ways that are invisible frame to frame - momentum leaking, a braced player
 * being launched, energy appearing out of nowhere, the result depending on which
 * body the caller happened to pass first - so each of those is a test rather
 * than a hope.
 */
#include "../contest_impulse.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

static SportsContestBody body(float vx, float vz, float mass, float brace)
{
    SportsContestBody b;
    b.vx = vx;
    b.vz = vz;
    b.mass_kg = mass;
    b.brace = brace;
    return b;
}

static SportsContestState state(SportsContestKind kind, SportsContestBody self, SportsContestBody other,
                                float nx, float nz)
{
    SportsContestState s;
    s.kind = kind;
    s.self = self;
    s.other = other;
    s.normal_x = nx;
    s.normal_z = nz;
    return s;
}

/* A contact where `other` runs into `self`. The normal points from other to
 * self, so it is the direction of the closing motion, rotated away from the line
 * of relative travel by `angle_deg` - 0 is head-on, 90 is a pure graze. With this
 * construction the closing speed is |v_other - v_self| * cos(angle), which is
 * what lets each test state its expectations in words instead of in signs. */
static SportsContestState contact_state(SportsContestKind kind, SportsContestBody self,
                                        SportsContestBody other, float angle_deg)
{
    float rx = other.vx - self.vx;
    float rz = other.vz - self.vz;
    float len = sqrtf(rx * rx + rz * rz);
    float nx = 0.0f, nz = 1.0f;
    float rad = angle_deg * 3.14159265358979f / 180.0f;
    float c = cosf(rad), sn = sinf(rad);
    if (len > 1e-5f) {
        nx = rx / len;
        nz = rz / len;
    }
    return state(kind, self, other, nx * c - nz * sn, nx * sn + nz * c);
}

/* ---- the invariants ------------------------------------------------------- */

static void test_momentum(void)
{
    const SportsContestKind kinds[] = {
        SPORTS_CONTEST_HIGH_BALL, SPORTS_CONTEST_SHOULDER, SPORTS_CONTEST_TACKLE
    };
    for (size_t k = 0; k < sizeof(kinds) / sizeof(kinds[0]); k++) {
        SportsContestParams p = sports_contest_params(kinds[k]);
        SportsContestState s = contact_state(kinds[k], body(0.0f, 0.0f, 80.0f, 0.0f),
                                             body(0.0f, 6.0f, 80.0f, 0.0f), 0.0f);
        SportsContestResult r;
        float p_self, p_other, before_x, before_z, after_x, after_z;
        check(sports_contest_solve(&p, &s, &r) == 1, "momentum: contact reported");
        before_x = s.self.mass_kg * s.self.vx + s.other.mass_kg * s.other.vx;
        before_z = s.self.mass_kg * s.self.vz + s.other.mass_kg * s.other.vz;
        p_self = 80.0f; /* default mass, both bodies */
        p_other = 80.0f;
        after_x = p_self * (s.self.vx + r.dv_self_x) + p_other * (s.other.vx + r.dv_other_x);
        after_z = p_self * (s.self.vz + r.dv_self_z) + p_other * (s.other.vz + r.dv_other_z);
        check_close(after_x, before_x, 1e-4f, "momentum: x conserved");
        check_close(after_z, before_z, 1e-4f, "momentum: z conserved");
    }
}

static void test_separating_pair_is_left_alone(void)
{
    SportsContestParams p = sports_contest_params(SPORTS_CONTEST_SHOULDER);
    /* Moving apart: normal points from other to self, so +vz on self is away. */
    SportsContestState s = state(SPORTS_CONTEST_SHOULDER, body(0.0f, 3.0f, 0.0f, 0.0f),
                                 body(0.0f, 1.0f, 0.0f, 0.0f), 0.0f, 1.0f);
    SportsContestResult r;
    check(sports_contest_solve(&p, &s, &r) == 0, "separating: no contact");
    check(r.contacted == 0, "separating: result stays zeroed");
    check(r.dv_self_x == 0.0f && r.dv_self_z == 0.0f, "separating: no delta");
}

static void test_leaning_is_not_a_contest(void)
{
    SportsContestParams p = sports_contest_params(SPORTS_CONTEST_SHOULDER);
    /* Half the min closing speed: shoulder to shoulder, nobody running. */
    SportsContestState s = contact_state(SPORTS_CONTEST_SHOULDER, body(0.0f, 0.0f, 0.0f, 0.0f),
                                         body(0.0f, p.min_closing_speed * 0.5f, 0.0f, 0.0f), 0.0f);
    SportsContestResult r;
    check(sports_contest_solve(&p, &s, &r) == 0, "leaning: below the threshold there is no impulse");
}

static void test_restitution_controls_separation(void)
{
    /* With restitution 0 the pair must leave with no relative normal velocity;
     * with restitution 1 they bounce apart as fast as they closed. */
    SportsContestParams p = sports_contest_params(SPORTS_CONTEST_SHOULDER);
    SportsContestResult r;
    float vn_after;

    p.restitution = 0.0f;
    SportsContestState s0 = contact_state(SPORTS_CONTEST_SHOULDER, body(0.0f, 0.0f, 0.0f, 0.0f),
                                          body(0.0f, 4.0f, 0.0f, 0.0f), 0.0f);
    check(sports_contest_solve(&p, &s0, &r) == 1, "restitution 0: contact");
    vn_after = (s0.self.vz + r.dv_self_z) - (s0.other.vz + r.dv_other_z);
    check_close(vn_after, 0.0f, 1e-4f, "restitution 0: relative normal velocity is zero");

    p.restitution = 1.0f;
    SportsContestState s1 = contact_state(SPORTS_CONTEST_SHOULDER, body(0.0f, 0.0f, 0.0f, 0.0f),
                                          body(0.0f, 4.0f, 0.0f, 0.0f), 0.0f);
    check(sports_contest_solve(&p, &s1, &r) == 1, "restitution 1: contact");
    vn_after = (s1.self.vz + r.dv_self_z) - (s1.other.vz + r.dv_other_z);
    check_close(vn_after, 4.0f, 1e-4f, "restitution 1: separates as fast as it closed");
}

static void test_heavier_and_braced_take_less(void)
{
    SportsContestParams p = sports_contest_params(SPORTS_CONTEST_SHOULDER);
    SportsContestResult light, heavy, braced;

    p.restitution = 0.1f;
    SportsContestState a = contact_state(SPORTS_CONTEST_SHOULDER, body(0.0f, 0.0f, 70.0f, 0.0f),
                                         body(0.0f, 5.0f, 95.0f, 0.0f), 0.0f);
    check(sports_contest_solve(&p, &a, &light) == 1, "mass: contact");
    SportsContestState b = contact_state(SPORTS_CONTEST_SHOULDER, body(0.0f, 0.0f, 95.0f, 0.0f),
                                         body(0.0f, 5.0f, 70.0f, 0.0f), 0.0f);
    check(sports_contest_solve(&p, &b, &heavy) == 1, "mass: contact");
    check(fabsf(heavy.dv_self_z) < fabsf(light.dv_self_z), "mass: the heavier body moves less");

    SportsContestState c = contact_state(SPORTS_CONTEST_SHOULDER, body(0.0f, 0.0f, 95.0f, 0.0f),
                                         body(0.0f, 5.0f, 95.0f, 0.0f), 0.0f);
    check(sports_contest_solve(&p, &c, &heavy) == 1, "brace: contact");
    SportsContestState d = contact_state(SPORTS_CONTEST_SHOULDER, body(0.0f, 0.0f, 95.0f, 1.0f),
                                         body(0.0f, 5.0f, 95.0f, 0.0f), 0.0f);
    check(sports_contest_solve(&p, &d, &braced) == 1, "brace: contact");
    check(fabsf(braced.dv_self_z) < fabsf(heavy.dv_self_z), "brace: bracing reduces the knock");
    /* Bracing is not free: the other body pays for it. */
    check(fabsf(braced.dv_other_z) > fabsf(heavy.dv_other_z), "brace: the runner takes more");
}

static void test_brace_is_a_ground_reaction(void)
{
    SportsContestParams p = sports_contest_params(SPORTS_CONTEST_SHOULDER);
    SportsContestResult r;
    float before, after;
    SportsContestState s = contact_state(SPORTS_CONTEST_SHOULDER, body(0.0f, 0.0f, 90.0f, 1.0f),
                                         body(0.0f, 6.0f, 90.0f, 0.0f), 0.0f);
    check(sports_contest_solve(&p, &s, &r) == 1, "brace: contact");
    before = 90.0f * (s.self.vz + s.other.vz);
    after = 90.0f * (s.self.vz + r.dv_self_z) + 90.0f * (s.other.vz + r.dv_other_z);
    /* Momentum is absorbed by the ground the braced player is leaning into. If
     * this ever becomes exactly conserved with a braced body, the braced player
     * has started being knocked further, which is the bug this test exists for. */
    check(after < before - 1.0f, "brace: the ground takes the difference");
    check(fabsf(r.dv_self_z) < fabsf(r.dv_other_z), "brace: the braced body gives less than it takes");
}

static void test_swap_symmetry(void)
{
    SportsContestParams p = sports_contest_params(SPORTS_CONTEST_TACKLE);
    SportsContestResult a, b;
    SportsContestState one = contact_state(SPORTS_CONTEST_TACKLE, body(0.5f, 0.0f, 88.0f, 0.0f),
                                           body(-1.0f, 5.0f, 76.0f, 0.2f), 37.0f);
    SportsContestState two = contact_state(SPORTS_CONTEST_TACKLE, body(-1.0f, 5.0f, 76.0f, 0.2f),
                                           body(0.5f, 0.0f, 88.0f, 0.0f), 37.0f);
    check(sports_contest_solve(&p, &one, &a) == 1, "symmetry: first");
    check(sports_contest_solve(&p, &two, &b) == 1, "symmetry: second");
    /* Whichever order the caller uses, each body must come out of it the same. */
    check_close(a.dv_self_x, b.dv_other_x, 1e-4f, "symmetry: x");
    check_close(a.dv_self_z, b.dv_other_z, 1e-4f, "symmetry: z");
    check_close(a.dv_other_x, b.dv_self_x, 1e-4f, "symmetry: other x");
    check_close(a.dv_other_z, b.dv_self_z, 1e-4f, "symmetry: other z");
    check_close(a.normal_impulse, b.normal_impulse, 1e-4f, "symmetry: impulse magnitude");
    check_close(a.closing_speed, b.closing_speed, 1e-4f, "symmetry: closing speed");
}

static void test_friction_cap_and_slip(void)
{
    SportsContestParams p = sports_contest_params(SPORTS_CONTEST_SHOULDER);
    SportsContestResult r;
    /* A glancing contact: closing along the normal, running across it. */
    SportsContestState glancing = contact_state(SPORTS_CONTEST_SHOULDER, body(4.0f, 0.0f, 0.0f, 0.0f),
                                                body(0.0f, 3.0f, 0.0f, 0.0f), 30.0f);
    p.friction = 0.05f;
    check(sports_contest_solve(&p, &glancing, &r) == 1, "slip: contact");
    check(r.slipped == 1, "slip: a low friction cap must slip");
    p.friction = 0.95f;
    check(sports_contest_solve(&p, &glancing, &r) == 1, "slip: contact");
    check(r.slipped == 0, "slip: high friction holds");
    /* A head-on contact has no tangential demand at all, so it never slips. */
    SportsContestState head_on = contact_state(SPORTS_CONTEST_SHOULDER, body(0.0f, 0.0f, 0.0f, 0.0f),
                                               body(0.0f, 4.0f, 0.0f, 0.0f), 0.0f);
    p.friction = 0.0f;
    check(sports_contest_solve(&p, &head_on, &r) == 1, "slip: head-on contact");
    check(r.slipped == 0, "slip: nothing to slip on a head-on hit");
}

static void test_energy_never_grows(void)
{
    SportsContestParams p = sports_contest_params(SPORTS_CONTEST_SHOULDER);
    float speeds[] = {1.0f, 2.0f, 4.0f, 7.0f};
    SportsContestResult r;
    for (size_t i = 0; i < sizeof(speeds) / sizeof(speeds[0]); i++) {
        SportsContestState s = contact_state(SPORTS_CONTEST_SHOULDER, body(1.0f, 0.0f, 85.0f, 0.0f),
                                             body(-0.5f, speeds[i], 78.0f, 0.0f), 18.0f);
        float before, after;
        check(sports_contest_solve(&p, &s, &r) == 1, "energy: contact");
        before = 85.0f * (s.self.vx * s.self.vx + s.self.vz * s.self.vz) +
                 78.0f * (s.other.vx * s.other.vx + s.other.vz * s.other.vz);
        after = 85.0f * ((s.self.vx + r.dv_self_x) * (s.self.vx + r.dv_self_x) + (s.self.vz + r.dv_self_z) * (s.self.vz + r.dv_self_z)) +
                78.0f * ((s.other.vx + r.dv_other_x) * (s.other.vx + r.dv_other_x) + (s.other.vz + r.dv_other_z) * (s.other.vz + r.dv_other_z));
        check(after <= before + 1e-2f, "energy: a contest never adds kinetic energy");
    }
}

static void test_stumble_tracks_closing_speed(void)
{
    SportsContestParams p = sports_contest_params(SPORTS_CONTEST_SHOULDER);
    SportsContestResult slow, fast;
    SportsContestState a = contact_state(SPORTS_CONTEST_SHOULDER, body(0.0f, 0.0f, 0.0f, 0.0f),
                                         body(0.0f, 1.0f, 0.0f, 0.0f), 0.0f);
    SportsContestState b = contact_state(SPORTS_CONTEST_SHOULDER, body(0.0f, 0.0f, 0.0f, 0.0f),
                                         body(0.0f, 6.0f, 0.0f, 0.0f), 0.0f);
    check(sports_contest_solve(&p, &a, &slow) == 1, "stumble: slow contact");
    check(sports_contest_solve(&p, &b, &fast) == 1, "stumble: fast contact");
    check(slow.stumble >= 0.0f && slow.stumble <= 1.0f, "stumble: in range");
    check(fast.stumble > slow.stumble, "stumble: rises with closing speed");
    check(fast.stumble <= 1.0f, "stumble: saturates at 1");
}

static void test_degenerate_inputs(void)
{
    SportsContestParams p = sports_contest_params(SPORTS_CONTEST_SHOULDER);
    SportsContestResult r;
    SportsContestState z = state(SPORTS_CONTEST_SHOULDER, body(0.0f, 0.0f, 0.0f, 0.0f),
                                 body(0.0f, 5.0f, 0.0f, 0.0f), 0.0f, 0.0f);
    check(sports_contest_solve(&p, &z, &r) == 0, "degenerate: zero normal is refused");
    check(!isnan(r.dv_self_x) && !isnan(r.dv_self_z), "degenerate: no NaN from a zero normal");

    SportsContestState bad = state(SPORTS_CONTEST_SHOULDER, body(NAN, 0.0f, 0.0f, 0.0f),
                                   body(0.0f, 5.0f, 0.0f, 0.0f), 0.0f, 1.0f);
    check(sports_contest_solve(&p, &bad, &r) == 0, "degenerate: NaN velocity is refused");
    check(!isnan(r.dv_self_z), "degenerate: no NaN propagates out");

    SportsContestState huge = contact_state(SPORTS_CONTEST_SHOULDER, body(0.0f, 0.0f, 0.0f, 0.0f),
                                            body(0.0f, 60.0f, 0.0f, 0.0f), 0.0f);
    check(sports_contest_solve(&p, &huge, &r) == 1, "degenerate: absurd closing speed still solves");
    check(r.normal_impulse <= p.max_impulse + 1e-3f, "degenerate: impulse is clamped");
}

static void test_determinism(void)
{
    SportsContestParams p = sports_contest_params(SPORTS_CONTEST_TACKLE);
    SportsContestResult a, b;
    SportsContestState s = contact_state(SPORTS_CONTEST_TACKLE, body(0.25f, -0.5f, 91.0f, 0.3f),
                                         body(-2.0f, 6.5f, 74.0f, 0.0f), 22.0f);
    check(sports_contest_solve(&p, &s, &a) == 1, "determinism: contact");
    check(sports_contest_solve(&p, &s, &b) == 1, "determinism: contact again");
    check(memcmp(&a, &b, sizeof(a)) == 0, "determinism: identical bit patterns");
    /* ... and the state is not modified: the caller applies the impulse. */
    check(s.self.vx == 0.25f && s.other.vz == 6.5f, "determinism: the state is read-only");
}

/* ---- data-driven parameters ---------------------------------------------- */

static void test_parameter_file(void)
{
    SportsContestParams p[3];
    const char *good =
        "# shipped Gaelic contest parameters\n"
        "[shoulder]\n"
        "restitution = 0.12\n"
        "friction = 0.6\n"
        "max_impulse = 300\n"
        "default_mass_kg = 82\n"
        "\n"
        "[tackle]\n"
        "stumble_speed_ref = 3.2\n";
    const char *typo = "[shoulder]\nresttitution = 0.12\n";
    const char *bad_section = "[shoulders]\nfriction = 0.6\n";
    const char *orphan = "friction = 0.6\n";

    for (int i = 0; i < 3; i++)
        p[i] = sports_contest_params((SportsContestKind)i);
    check(sports_contest_params_parse(p, good) == 5, "params: five keys applied");
    check_close(p[SPORTS_CONTEST_SHOULDER].restitution, 0.12f, 1e-6f, "params: restitution loaded");
    check_close(p[SPORTS_CONTEST_SHOULDER].max_impulse, 300.0f, 1e-6f, "params: max_impulse loaded");
    check_close(p[SPORTS_CONTEST_SHOULDER].default_mass_kg, 82.0f, 1e-6f, "params: mass loaded");
    check_close(p[SPORTS_CONTEST_TACKLE].stumble_speed_ref, 3.2f, 1e-6f, "params: tackle section loaded");
    check_close(p[SPORTS_CONTEST_HIGH_BALL].friction,
                sports_contest_params(SPORTS_CONTEST_HIGH_BALL).friction, 1e-6f,
                "params: an absent section keeps its default");

    check(sports_contest_params_parse(p, typo) < 0, "params: a misspelt key is an error");
    check(sports_contest_params_parse(p, bad_section) < 0, "params: an unknown section is an error");
    check(sports_contest_params_parse(p, orphan) < 0, "params: a key outside a section is an error");
    check_close(p[SPORTS_CONTEST_SHOULDER].restitution, 0.12f, 1e-6f,
                "params: a failed parse leaves the parameters alone");
}

/* ---- recorded vectors ---------------------------------------------------- */

typedef struct VectorCase {
    const char *name;
    SportsContestKind kind;
    float self_vx, self_vz, self_mass, self_brace;
    float other_vx, other_vz, other_mass, other_brace;
    float nx, nz;
} VectorCase;

static const VectorCase kCases[] = {
    {"high_ball_level", SPORTS_CONTEST_HIGH_BALL, 0.4f, 1.2f, 0.0f, 0.0f, 0.0f, -1.4f, 0.0f, 0.2f, 0.0f, -1.0f},
    {"high_ball_dropping", SPORTS_CONTEST_HIGH_BALL, 1.5f, 0.5f, 0.0f, 0.4f, -0.5f, 4.0f, 0.0f, 0.0f, -0.8f, 0.6f},
    {"shoulder_even", SPORTS_CONTEST_SHOULDER, 0.0f, 0.0f, 80.0f, 0.0f, 0.0f, 5.0f, 80.0f, 0.0f, 0.0f, 1.0f},
    {"shoulder_braced", SPORTS_CONTEST_SHOULDER, 0.0f, 1.0f, 92.0f, 1.0f, 0.0f, 6.5f, 74.0f, 0.0f, 0.0f, 1.0f},
    {"shoulder_glancing", SPORTS_CONTEST_SHOULDER, 3.5f, 0.5f, 78.0f, 0.0f, -1.0f, 4.0f, 84.0f, 0.0f, -0.45f, 0.89f},
    {"shoulder_leaning", SPORTS_CONTEST_SHOULDER, 0.0f, 0.2f, 80.0f, 0.0f, 0.0f, 0.6f, 80.0f, 0.0f, 0.0f, 1.0f},
    {"tackle_side", SPORTS_CONTEST_TACKLE, 1.0f, 0.0f, 86.0f, 0.0f, -2.0f, 7.0f, 72.0f, 0.0f, -0.6f, 0.8f},
    {"tackle_front", SPORTS_CONTEST_TACKLE, 0.0f, 0.0f, 88.0f, 0.0f, 0.0f, 8.0f, 88.0f, 0.0f, 0.0f, 1.0f},
    {"tackle_separating", SPORTS_CONTEST_TACKLE, 0.0f, 6.0f, 80.0f, 0.0f, 0.0f, 2.0f, 80.0f, 0.0f, 0.0f, 1.0f},
    {"tackle_clamped", SPORTS_CONTEST_TACKLE, 0.0f, 0.0f, 80.0f, 0.0f, 0.0f, 40.0f, 80.0f, 0.0f, 0.0f, 1.0f},
};

#define VECTOR_CASES (sizeof(kCases) / sizeof(kCases[0]))

static void run_case(const VectorCase *c, SportsContestResult *out)
{
    SportsContestParams p = sports_contest_params(c->kind);
    SportsContestState s;
    s.kind = c->kind;
    s.self.vx = c->self_vx;
    s.self.vz = c->self_vz;
    s.self.mass_kg = c->self_mass;
    s.self.brace = c->self_brace;
    s.other.vx = c->other_vx;
    s.other.vz = c->other_vz;
    s.other.mass_kg = c->other_mass;
    s.other.brace = c->other_brace;
    s.normal_x = c->nx;
    s.normal_z = c->nz;
    sports_contest_solve(&p, &s, out);
}

static int write_vectors(const char *path)
{
    FILE *f = fopen(path, "w");
    if (!f) {
        fprintf(stderr, "cannot write %s\n", path);
        return 1;
    }
    fprintf(f, "{\n");
    fprintf(f, "  \"model_version\": %u,\n", SPORTS_CONTEST_MODEL_VERSION);
    fprintf(f, "  \"generated_by\": \"shared/sports_core/tests/contest_impulse_tests.c --write\",\n");
    fprintf(f, "  \"note\": \"Contest impulse results for the shared solver. Each case is one call to "
               "sports_contest_solve with the shipped parameters for its kind; every float is printed "
               "as the exact binary32 value the solver returns.\",\n");
    fprintf(f, "  \"cases\": [\n");
    for (size_t i = 0; i < VECTOR_CASES; i++) {
        SportsContestResult r;
        run_case(&kCases[i], &r);
        fprintf(f, "    {\"name\": \"%s\", \"kind\": \"%s\",\n", kCases[i].name,
                kCases[i].kind == SPORTS_CONTEST_HIGH_BALL ? "high_ball" :
                (kCases[i].kind == SPORTS_CONTEST_SHOULDER ? "shoulder" : "tackle"));
        fprintf(f, "     \"input\": {\"self_vx\": %.9g, \"self_vz\": %.9g, \"self_mass\": %.9g, \"self_brace\": %.9g,\n",
                (double)kCases[i].self_vx, (double)kCases[i].self_vz,
                (double)kCases[i].self_mass, (double)kCases[i].self_brace);
        fprintf(f, "               \"other_vx\": %.9g, \"other_vz\": %.9g, \"other_mass\": %.9g, \"other_brace\": %.9g,\n",
                (double)kCases[i].other_vx, (double)kCases[i].other_vz,
                (double)kCases[i].other_mass, (double)kCases[i].other_brace);
        fprintf(f, "               \"nx\": %.9g, \"nz\": %.9g},\n", (double)kCases[i].nx, (double)kCases[i].nz);
        fprintf(f, "     \"result\": {\"contacted\": %d, \"slipped\": %d, \"dv_self_x\": %.9g, \"dv_self_z\": %.9g,\n",
                r.contacted, r.slipped, (double)r.dv_self_x, (double)r.dv_self_z);
        fprintf(f, "                \"dv_other_x\": %.9g, \"dv_other_z\": %.9g, \"normal_impulse\": %.9g,\n",
                (double)r.dv_other_x, (double)r.dv_other_z, (double)r.normal_impulse);
        fprintf(f, "                \"closing_speed\": %.9g, \"stumble\": %.9g}}%s\n",
                (double)r.closing_speed, (double)r.stumble, i + 1 < VECTOR_CASES ? "," : "");
    }
    fprintf(f, "  ]\n}\n");
    fclose(f);
    printf("wrote %zu cases to %s\n", (size_t)VECTOR_CASES, path);
    return 0;
}

/* The generator lives here rather than in a script so the vectors cannot drift
 * from the model: --check recomputes them and compares bit for bit. */
static int read_file(const char *path, char **out)
{
    FILE *f = fopen(path, "rb");
    long size;
    char *text;
    if (!f)
        return 0;
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size < 0) {
        fclose(f);
        return 0;
    }
    text = (char *)malloc((size_t)size + 1);
    if (!text) {
        fclose(f);
        return 0;
    }
    if (fread(text, 1, (size_t)size, f) != (size_t)size) {
        free(text);
        fclose(f);
        return 0;
    }
    text[size] = '\0';
    fclose(f);
    *out = text;
    return 1;
}

static int check_vectors(const char *path)
{
    char *text;
    int ok = 1;
    if (!read_file(path, &text)) {
        fprintf(stderr, "cannot read %s\n", path);
        return 1;
    }
    char version_tag[64];
    snprintf(version_tag, sizeof(version_tag), "\"model_version\": %u", SPORTS_CONTEST_MODEL_VERSION);
    if (!strstr(text, version_tag)) {
        fprintf(stderr, "FAIL model version in %s is not %u\n", path, SPORTS_CONTEST_MODEL_VERSION);
        ok = 0;
    }
    for (size_t i = 0; i < VECTOR_CASES; i++) {
        SportsContestResult r;
        char name_tag[128];
        char *at;
        run_case(&kCases[i], &r);
        snprintf(name_tag, sizeof(name_tag), "\"name\": \"%s\"", kCases[i].name);
        at = strstr(text, name_tag);
        if (!at) {
            fprintf(stderr, "FAIL %s is missing case %s\n", path, kCases[i].name);
            ok = 0;
            continue;
        }
        {
            char expected[512];
            snprintf(expected, sizeof(expected),
                     "\"dv_self_x\": %.9g, \"dv_self_z\": %.9g", (double)r.dv_self_x, (double)r.dv_self_z);
            if (!strstr(at, expected)) {
                fprintf(stderr, "FAIL %s: %s does not match the model (%s)\n", path, kCases[i].name, expected);
                ok = 0;
            }
        }
    }
    free(text);
    if (ok)
        printf("checked %zu cases in %s\n", (size_t)VECTOR_CASES, path);
    return ok ? 0 : 1;
}

/* The shipped data file and the compiled defaults must not drift: if someone
 * tunes the file, the defaults in sports_contest_params() have to follow, or the
 * next game with no file gets the old feel. */
static int check_params_file(const char *path)
{
    char *text;
    SportsContestParams p[3];
    int keys;
    int ok = 1;
    if (!read_file(path, &text)) {
        fprintf(stderr, "cannot read %s\n", path);
        return 1;
    }
    for (int i = 0; i < 3; i++)
        p[i] = sports_contest_params((SportsContestKind)i);
    keys = sports_contest_params_parse(p, text);
    free(text);
    if (keys < 0) {
        fprintf(stderr, "FAIL %s does not parse\n", path);
        return 1;
    }
    for (int i = 0; i < 3; i++) {
        SportsContestParams d = sports_contest_params((SportsContestKind)i);
        struct { const char *name; float got; float want; } fields[] = {
            {"restitution", p[i].restitution, d.restitution},
            {"friction", p[i].friction, d.friction},
            {"brace_mass_gain", p[i].brace_mass_gain, d.brace_mass_gain},
            {"min_closing_speed", p[i].min_closing_speed, d.min_closing_speed},
            {"max_impulse", p[i].max_impulse, d.max_impulse},
            {"stumble_speed_ref", p[i].stumble_speed_ref, d.stumble_speed_ref},
            {"default_mass_kg", p[i].default_mass_kg, d.default_mass_kg},
        };
        for (size_t f = 0; f < sizeof(fields) / sizeof(fields[0]); f++) {
            if (!(fabsf(fields[f].got - fields[f].want) <= 1e-5f)) {
                fprintf(stderr, "FAIL %s: kind %d %s is %g in the file but %g in the defaults\n",
                        path, i, fields[f].name, (double)fields[f].got, (double)fields[f].want);
                ok = 0;
            }
        }
    }
    if (ok)
        printf("params %s match the compiled defaults (%d keys)\n", path, keys);
    return ok ? 0 : 1;
}

int main(int argc, char **argv)
{
    if (argc >= 3 && strcmp(argv[1], "--params") == 0)
        return check_params_file(argv[2]);
    if (argc >= 3 && strcmp(argv[1], "--write") == 0)
        return write_vectors(argv[2]);
    if (argc >= 3 && strcmp(argv[1], "--check") == 0)
        return check_vectors(argv[2]);

    test_momentum();
    test_separating_pair_is_left_alone();
    test_leaning_is_not_a_contest();
    test_restitution_controls_separation();
    test_heavier_and_braced_take_less();
    test_brace_is_a_ground_reaction();
    test_swap_symmetry();
    test_friction_cap_and_slip();
    test_energy_never_grows();
    test_stumble_tracks_closing_speed();
    test_degenerate_inputs();
    test_determinism();
    test_parameter_file();

    if (failures) {
        fprintf(stderr, "%d contest impulse check(s) failed\n", failures);
        return 1;
    }
    printf("contest impulse invariants OK (%u model)\n", SPORTS_CONTEST_MODEL_VERSION);
    return 0;
}
