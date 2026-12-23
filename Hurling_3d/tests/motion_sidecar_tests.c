/*
 * motion_sidecar_tests.c — Hurling's #829 contract.
 *
 * The generated hurler_*.motion.json sidecars (forge.py motion-sidecar
 * --profile hurling) must mirror the compiled-in ACTION_CLIPS table in
 * src/main.c exactly — same clips (GLB names), segments, rates and contactBy
 * (0 none, 1 foot, 2 hand, 3 hook reach, 4 head reach, 5 hurley bas). The
 * game keeps those constants as fallback; these tests pin both directions.
 */
#include "motion_sidecar.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int failures = 0;

static void expect(int cond, const char *what)
{
    if (!cond) { printf("FAIL: %s\n", what); failures++; }
}

/* Mirror of ACTION_CLIPS in src/main.c (hurling: GLB clip names). */
static const struct {
    const char *name, *clip;
    float start, end, rate;
    int contact;
} EXPECT[] = {
    { "kick",        "strike_overhead",  0.00f, 1.20f, 1.00f, 5 },
    { "free_kick",   "strike_ground",    0.00f, 0.90f, 1.00f, 5 },
    { "kickout",     "puckout",          0.00f, 1.70f, 1.00f, 5 },
    { "ground_kick", "strike_ground",    0.00f, 0.90f, 1.00f, 5 },
    { "handpass",    "handpass",         0.00f, 0.80f, 1.00f, 2 },
    { "solo",        "solo_run",         0.00f, 0.70f, 0.946f, 0 },
    { "pickup",      "pickup_flick",     0.00f, 1.00f, 1.00f, 0 },
    { "tackle",      "block_hook",       0.00f, 0.80f, 1.00f, 0 },
    { "dive",        "block_hook",       0.00f, 0.80f, 0.5128f, 0 },
    { "catch",       "catch_high",       0.00f, 1.10f, 1.00f, 0 },
    { "hook",        "block_hook",       0.00f, 0.80f, 1.00f, 3 },
    { "head_hit",    "hit_react",        0.00f, 0.70f, 1.00f, 4 },
    { "trip",        "shoulder_charge",  0.00f, 0.90f, 1.00f, 0 },
    { "fall",        "knocked_down",     0.00f, 1.60f, 1.00f, 0 },
};
#define N_EXPECT ((int)(sizeof EXPECT / sizeof EXPECT[0]))

static int row_index(const MotionSidecar *ms, const char *name)
{
    int i;
    for (i = 0; i < ms->n_actions; i++)
        if (!strcmp(ms->action_name[i], name)) return i;
    return -1;
}

static void check_sidecar(const char *path)
{
    MotionSidecar ms;
    int i;
    char what[256];

    if (!motion_sidecar_load(path, &ms)) {
        printf("FAIL: %s did not load\n", path);
        failures++;
        return;
    }
    /* hurling profile: sliotar + grip clearance from main.c/outsideBall */
    expect(fabsf(ms.ball_radius - 0.0365f) < 1e-4f, "ball radius is the sliotar 0.0365");
    expect(fabsf(ms.ball_clearance - 0.012f) < 1e-4f, "ball clearance is 0.012");
    /* hurling declares no stride curve; the hurler rig has no finger joints */
    expect(ms.has_stride == 0, "no stride_limit block for hurling");
    expect(ms.has_fingers == 0, "no finger joints in the hurler rig");
    /* sockets: fit-resolved bone attachments */
    expect(ms.n_sockets == 4, "four sockets declared");
    {
        static const struct { const char *name, *bone; } SO[4] = {
            { "helmet", "head" }, { "hurley_grip", "R_hand" },
            { "hurley", "hurley" }, { "ball_carry", "L_hand" },
        };
        int s;
        for (s = 0; s < 4; s++) {
            int found = 0, k;
            for (k = 0; k < ms.n_sockets; k++)
                if (!strcmp(ms.socket_name[k], SO[s].name)) {
                    found = !strcmp(ms.socket_bone[k], SO[s].bone);
                    break;
                }
            snprintf(what, sizeof what, "socket %s -> %s", SO[s].name, SO[s].bone);
            expect(found, what);
        }
    }
    /* action rows == ACTION_CLIPS mirror */
    expect(ms.n_actions == N_EXPECT, "14 authored action rows");
    for (i = 0; i < N_EXPECT; i++) {
        int r = row_index(&ms, EXPECT[i].name);
        snprintf(what, sizeof what, "row %s present", EXPECT[i].name);
        expect(r >= 0, what);
        if (r < 0) continue;
        snprintf(what, sizeof what, "%s clip %s", EXPECT[i].name, EXPECT[i].clip);
        expect(!strcmp(ms.action_clip[r], EXPECT[i].clip), what);
        snprintf(what, sizeof what, "%s segment %.2f-%.2f", EXPECT[i].name, EXPECT[i].start, EXPECT[i].end);
        expect(fabsf(ms.action_start[r] - EXPECT[i].start) < 1e-3f &&
               fabsf(ms.action_end[r] - EXPECT[i].end) < 1e-3f, what);
        snprintf(what, sizeof what, "%s rate %.2f", EXPECT[i].name, EXPECT[i].rate);
        expect(fabsf(ms.action_rate[r] - EXPECT[i].rate) < 1e-3f, what);
        snprintf(what, sizeof what, "%s contactBy %d", EXPECT[i].name, EXPECT[i].contact);
        expect(ms.action_contact[r] == EXPECT[i].contact, what);
    }
    /* GAME_ACT_BLOCK is trigger-resolved and carries no authored row */
    expect(row_index(&ms, "block") < 0, "no authored row for block");
}

/* ---- #920 strict-consumption fixture matrix (motion_meta gates) ----------
 * Value precedence contract (docs/sidecar/HURLING_SIDECAR.md):
 *     legacy .grip override > motion sidecar > compiled-in tables
 * Hurling ships no .grip files; the tests below pin the two live layers:
 * a validated sidecar overrides the compiled-in tables as a whole, and a
 * missing/invalid sidecar keeps the complete compiled-in fallback (never a
 * partial application). */
#include "motion_meta.h"

/* Mirror of CLIP_NAMES in src/main.c (GLB animation names). */
static const char *const kClipNames[] = {
    "sprint", "strike_overhead", "catch_high", "idle", "handpass", "puckout",
    "solo_run", "knocked_down", "get_up", "block_hook", "pickup_flick",
    "strike_ground", "hit_react", "shoulder_charge", "celebrate", "jog",
};
#define N_CLIPS ((int)(sizeof kClipNames / sizeof kClipNames[0]))

#define FIXDIR "tests/data/motion_sidecar/"
#define GLB "assets/hurler_home.glb"

static int load_fixture(HurlingMotionMeta *m, const char *name, char *diag, size_t n)
{
    char path[256];
    snprintf(path, sizeof path, FIXDIR "%s", name);
    return hurling_motion_meta_load_path(m, path, GLB, kClipNames, N_CLIPS, diag, n);
}

static void expect_rejected(const char *name, const char *diag_needle, const char *what)
{
    HurlingMotionMeta m;
    char diag[256];
    int ok = load_fixture(&m, name, diag, sizeof diag);
    expect(!ok, what);
    expect(!m.valid && m.applied == 0, "rejected sidecar leaves no partial state");
    if (diag_needle) {
        char label[640];
        snprintf(label, sizeof label, "%s: diagnostic names '%s' (got: %s)", what, diag_needle, diag);
        expect(strstr(diag, diag_needle) != NULL, label);
    }
}

static void check_meta_gates(void)
{
    HurlingMotionMeta m;
    char diag[256];

    /* valid: the shipped sidecar applies over the compiled-in tables */
    expect(hurling_motion_meta_load(&m, GLB, kClipNames, N_CLIPS, diag, sizeof diag),
           "shipped hurler_home sidecar applies");
    expect(m.valid && m.applied == 14, "14 action rows applied");
    expect(m.has_row[GAME_ACT_KICK] && m.clip[GAME_ACT_KICK] == 1, "kick -> strike_overhead");
    expect(m.contact[GAME_ACT_KICK] == 5 && m.contact_frame[GAME_ACT_KICK] == 17,
           "kick hurley_bas contact frame 17");
    expect(fabsf(m.contact_s[GAME_ACT_KICK] - 0.5667f) < 0.001f, "kick contact time from sidecar");
    /* core action set: ground + overhead strike, lift, solo, hook/block, catch */
    expect(m.has_row[GAME_ACT_GROUND_KICK] && m.contact[GAME_ACT_GROUND_KICK] == 5,
           "ground strike (ground_kick) present");
    expect(m.has_row[GAME_ACT_FREE_KICK] && m.contact[GAME_ACT_FREE_KICK] == 5,
           "overhead/positioned strike (free_kick) present");
    expect(m.has_row[GAME_ACT_PICKUP] && m.contact[GAME_ACT_PICKUP] == 0, "lift (pickup) present");
    expect(m.has_row[GAME_ACT_SOLO] && m.contact[GAME_ACT_SOLO] == 0, "solo present");
    expect(m.has_row[GAME_ACT_HOOK] && m.has_row[GAME_ACT_TACKLE], "hook/block present");
    expect(m.has_row[GAME_ACT_CATCH] && m.contact[GAME_ACT_CATCH] == 0, "catch present");
    /* locomotion clips referenced by the corpus (idle/run/turn set) */
    expect(m.raw.n_sockets == 4, "hurley/helmet/ball sockets declared");
    /* missing contact stays missing, never fabricated */
    expect(m.contact_frame[GAME_ACT_CATCH] == -1 && m.contact[GAME_ACT_CATCH] == 0,
           "catch has no fabricated contact frame");
    /* absent sidecar: complete fallback, nothing partial */
    memset(&m, 0xAA, sizeof m);
    expect(!hurling_motion_meta_load(&m, "assets/definitely_missing.glb",
                                     kClipNames, N_CLIPS, diag, sizeof diag),
           "absent sidecar rejected");
    expect(!m.valid && m.applied == 0, "absent sidecar leaves fallback intact");
    expect(strstr(diag, "absent") != NULL, "absent diagnostic");

    expect_rejected("unsupported_version.motion.json", "schema", "unsupported version rejected");
    expect_rejected("malformed.motion.json", "invalid sidecar", "malformed JSON rejected");
    expect_rejected("hash_mismatch.motion.json", "hash", "content hash mismatch rejected");
    expect_rejected("unknown_action.motion.json", "phantom_kick",
                    "unknown action rejected (atomic: known rows not partially applied)");
    expect_rejected("missing_bone.motion.json", "tail_fin", "missing bone rejected");
    expect_rejected("out_of_range.motion.json", "out-of-range", "out-of-range values rejected");
}

int main(void)
{
    MotionSidecar ms;
    check_sidecar("assets/hurler_home.motion.json");
    check_sidecar("assets/hurler_away.motion.json");
    /* fallback contract: nothing loadable keeps the C constants */
    expect(!motion_sidecar_load("assets/definitely_missing.motion.json", &ms),
           "missing sidecar reports failure (game keeps constants)");
    check_meta_gates();
    if (failures) { printf("%d failures\n", failures); return 1; }
    printf("motion_sidecar_tests: all ok\n");
    return 0;
}
