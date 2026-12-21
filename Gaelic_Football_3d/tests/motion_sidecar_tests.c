/* motion_sidecar_tests.c - #829 acceptance: the shipped sidecar loads and its
 * values are identical to today's compiled-in constants, so consuming it
 * cannot change behaviour. Also covers the fallback and malformed-file paths.
 *
 * The expected values below ARE the constants in Gaelic_Football_3d/src/main.c
 * (ACTION_CLIPS, GA_LEG_MAX_STRIDE_SCALE 1.75, wrapHand finger indexes, BALL_R and
 * ballClear). If the C table ever changes deliberately, regenerate the sidecar
 * and update both together - that is the point of the file.
 */
#include "motion_sidecar.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails = 0;
#define CHECK(cond, ...) do { if (!(cond)) { fails++; \
    printf("  FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* Today's ACTION_CLIPS rows (clip name, start, end, rate, contactBy). */
typedef struct { const char *action, *clip; float start, end, rate; int contact; } ExpectRow;
static const ExpectRow EXPECT[] = {
    { "kick",        "kick_run",    0.10f, 1.15f, 1.12f, 1 },
    { "free_kick",   "kick_place",  0.05f, 1.55f, 1.12f, 1 },
    { "kickout",     "kick_out",    5.00f, 7.20f, 1.15f, 1 },
    { "ground_kick", "kick_place",  0.05f, 1.55f, 1.15f, 1 },
    { "handpass",    "hand_pass",   0.15f, 1.05f, 1.15f, 2 },
    { "solo",        "solo",        0.00f, 0.50f, 1.08f, 1 },
    { "bounce",      "run_ball",    0.00f, 0.79f, 1.25f, 0 },
    { "pickup",      "toe_lift",    0.00f, 0.62f, 1.08f, 0 },
    { "tackle",      "tackle_reach",0.45f, 1.15f, 1.20f, 0 },
    { "dive",        "dive_save",   0.30f, 1.80f, 1.15f, 0 },
    { "catch",       "catch",       0.82f, 1.70f, 1.08f, 0 },
    { "hook",        "hook",        0.00f, 1.29f, 1.25f, 3 },
    { "head_hit",    "head_hit",    0.00f, 0.92f, 1.10f, 4 },
    { "trip",        "trip",        0.00f, 0.90f, 1.00f, 0 },
    { "fall",        "knocked_down",0.00f, 1.50f, 1.15f, 0 },
};

static const MotionSidecar *find_action(const MotionSidecar *ms, const char *name)
{
    for (int i = 0; i < ms->n_actions; i++)
        if (strcmp(ms->action_name[i], name) == 0) return ms;
    return NULL;
}
static int action_index(const MotionSidecar *ms, const char *name)
{
    for (int i = 0; i < ms->n_actions; i++)
        if (strcmp(ms->action_name[i], name) == 0) return i;
    return -1;
}

int main(void)
{
    /* 1. missing file: loader refuses, caller keeps constants */
    {
        MotionSidecar ms;
        memset(&ms, 0x5a, sizeof ms);
        CHECK(motion_sidecar_load("assets/models/does_not_exist.motion.json", &ms) == 0,
              "missing file must not load");
    }

    /* 2. malformed files must not crash and must not load */
    {
        const char *bad = "ms_bad.motion.json"; /* #827 portable cwd path */
        FILE *f = fopen(bad, "w");
        CHECK(f != NULL, "create malformed sidecar fixture");
        if (!f) return 1;
        fputs("{ this is not json ]]] \"schema\": 42", f);
        fclose(f);
        MotionSidecar ms;
        CHECK(motion_sidecar_load(bad, &ms) == 0, "malformed file must not load");
        f = fopen(bad, "w");
        fputs("{\"schema\": \"sforge.motion_sidecar/1\", \"actions\": {}", f);
        fclose(f);
        CHECK(motion_sidecar_load(bad, &ms) == 0, "empty actions must not load");
    }

    /* 3. Hurling's checked-in producer artifact is also a C-reader fixture:
     * no finger map, Hurling identity, matching content/source hashes. */
    {
        const char *path = "../Hurling_3d/assets/hurler_squad.motion.json";
        const char *glb = "../Hurling_3d/assets/hurler_squad.glb";
        MotionSidecar hurl = {0};
        char digest[65];
        CHECK(motion_sidecar_load(path, &hurl), "Hurling sidecar loads without finger joints");
        if (hurl.valid) {
            CHECK(strcmp(hurl.sport, "hurling") == 0, "Hurling sport identity retained");
            CHECK(!hurl.has_fingers, "Hurling sidecar marks finger map absent");
            CHECK(hurl.n_actions == 14, "Hurling action table parsed (%d)", hurl.n_actions);
            {
                int kick = action_index(&hurl, "kick");
                CHECK(kick >= 0 && hurl.action_contact[kick] == 5,
                      "Hurling hurley contact parsed");
                if (kick >= 0)
                    CHECK(strcmp(hurl.action_contact_bone[kick], "hurley") == 0 &&
                          hurl.action_contact_frame[kick] == 17,
                          "Hurling contact frame/bone retained");
            }
            CHECK(motion_sidecar_source_matches(&hurl, glb), "Hurling source SHA-256 matches selected GLB");
            CHECK(!motion_sidecar_source_matches(&hurl,
                  "assets/models/gaelic_player.glb"), "Hurling provenance rejects another model");
            CHECK(motion_sidecar_content_digest(
                  "{\"content_sha256\":\"0000000000000000000000000000000000000000000000000000000000000000\",\"x\":1}",
                  digest), "content digest helper accepts canonical JSON fixture");
            CHECK(strcmp(digest, "0000000000000000000000000000000000000000000000000000000000000000") != 0,
                  "content digest helper computes rather than echoes the declared hash");
            CHECK(motion_sidecar_content_digest(
                  "{\"content_sha256\":\"0000000000000000000000000000000000000000000000000000000000000000\",\"z\":1,\"a\":{\"y\":2,\"x\":true}}",
                  digest) &&
                  strcmp(digest, "474c46e57c7a6a0ea9e262875246a4ebc5a4783e1f63194b6f63be1f7ad024ee") == 0,
                  "content digest uses recursively sorted compact JSON like Sprite Forge");
        }
    }
    CHECK(motion_sidecar_load(NULL, NULL) == 0, "null arguments fail safely");

    /* Tampering with a declared payload hash must be rejected atomically. */
    {
        const char *src = "../Hurling_3d/assets/hurler_squad.motion.json";
        const char *bad = "ms_bad_hash.motion.json"; /* #827 portable cwd path */
        FILE *f = fopen(src, "rb");
        long n;
        char *text = NULL;
        int wrote = 0;
        MotionSidecar untouched;
        CHECK(f != NULL, "open Hurling sidecar for hash-tamper fixture");
        if (f) {
            fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET);
            if (n > 0 && n < 16 * 1024 * 1024) {
                text = (char *)malloc((size_t)n + 1);
                if (text && fread(text, 1, (size_t)n, f) == (size_t)n) {
                    char *hash = strstr(text, "\"content_sha256\"");
                    if (hash) {
                        hash = strchr(hash, ':');
                        if (hash) {
                            hash = strchr(hash, '\"');
                            if (hash && hash[1]) hash[1] = hash[1] == '0' ? '1' : '0';
                        }
                    }
                    FILE *out = fopen(bad, "wb");
                    if (out) {
                        wrote = fwrite(text, 1, (size_t)n, out) == (size_t)n;
                        if (fclose(out) != 0) wrote = 0;
                    }
                }
            }
            free(text);
            fclose(f);
        }
        CHECK(wrote, "write tampered sidecar fixture");
        memset(&untouched, 0x5a, sizeof untouched);
        CHECK(wrote && motion_sidecar_load(bad, &untouched) == 0, "tampered content hash is rejected");
        CHECK(untouched.valid == 0x5a5a5a5a, "failed hash load leaves caller output untouched");
        remove(bad);
    }

    /* 4. the shipped sidecar loads and matches today's constants */
    MotionSidecar ms;
    int ok = motion_sidecar_load("assets/models/gaelic_player.motion.json", &ms);
    CHECK(ok, "shipped sidecar loads (run this from Gaelic_Football_3d/)");
    if (ok) {
        CHECK(ms.valid == 1, "valid flag set");
        /* stride curve == GA_LEG_MAX_STRIDE_SCALE / strideLimit() */
        CHECK(fabsf(ms.stride_scale_max - 1.75f) < 1e-4f, "stride_scale_max %.3f != 1.75", ms.stride_scale_max);
        CHECK(fabsf(ms.stride_speed_min - 1.0f) < 1e-4f, "stride_speed_min %.3f != 1.0", ms.stride_speed_min);
        CHECK(fabsf(ms.stride_speed_ref - 6.0f) < 1e-4f, "stride_speed_ref %.3f != 6.0", ms.stride_speed_ref);
        /* ball == BALL_R / default ballClear */
        CHECK(fabsf(ms.ball_radius - 0.11f) < 1e-4f, "ball_radius %.3f != 0.11", ms.ball_radius);
        CHECK(fabsf(ms.ball_clearance - 0.012f) < 1e-4f, "ball_clearance %.4f != 0.012", ms.ball_clearance);
        /* fingers == wrapHand()'s hard-coded indexes (group order:
         * index, middle, ring, pinky, thumb; chains base+10 / base+20) */
        {
            static const int left[5] = { 22, 23, 25, 24, 26 };
            static const int right[5] = { 27, 28, 30, 29, 31 };
            for (int g = 0; g < 5; g++) {
                CHECK(ms.fingers[0][g][0] == left[g], "left finger %d proximal %d != %d", g, ms.fingers[0][g][0], left[g]);
                CHECK(ms.fingers[0][g][1] == left[g] + 10, "left finger %d middle %d != %d", g, ms.fingers[0][g][1], left[g] + 10);
                CHECK(ms.fingers[0][g][2] == left[g] + 20, "left finger %d distal %d != %d", g, ms.fingers[0][g][2], left[g] + 20);
                CHECK(ms.fingers[1][g][0] == right[g], "right finger %d proximal %d != %d", g, ms.fingers[1][g][0], right[g]);
                CHECK(ms.fingers[1][g][1] == right[g] + 10, "right finger %d middle %d != %d", g, ms.fingers[1][g][1], right[g] + 10);
                CHECK(ms.fingers[1][g][2] == right[g] + 20, "right finger %d distal %d != %d", g, ms.fingers[1][g][2], right[g] + 20);
            }
        }
        /* action rows == ACTION_CLIPS */
        CHECK(ms.n_actions == (int)(sizeof EXPECT / sizeof EXPECT[0]),
              "action count %d != %d", ms.n_actions, (int)(sizeof EXPECT / sizeof EXPECT[0]));
        for (unsigned i = 0; i < sizeof EXPECT / sizeof EXPECT[0]; i++) {
            const ExpectRow *x = &EXPECT[i];
            int ai = action_index(&ms, x->action);
            CHECK(ai >= 0, "action %s missing", x->action);
            if (ai < 0) continue;
            CHECK(strcmp(ms.action_clip[ai], x->clip) == 0, "%s clip %s != %s", x->action, ms.action_clip[ai], x->clip);
            CHECK(fabsf(ms.action_start[ai] - x->start) < 1e-4f, "%s start %.2f != %.2f", x->action, ms.action_start[ai], x->start);
            CHECK(fabsf(ms.action_end[ai] - x->end) < 1e-4f, "%s end %.2f != %.2f", x->action, ms.action_end[ai], x->end);
            CHECK(fabsf(ms.action_rate[ai] - x->rate) < 1e-4f, "%s rate %.2f != %.2f", x->action, ms.action_rate[ai], x->rate);
            CHECK(ms.action_contact[ai] == x->contact, "%s contact %d != %d", x->action, ms.action_contact[ai], x->contact);
        }
        /* measured contact data is present and in range for contact actions */
        for (int i = 0; i < ms.n_actions; i++) {
            if (ms.action_contact[i] == 0) continue;
            CHECK(ms.action_contact_frame[i] >= 0, "%s contact_frame missing", ms.action_name[i]);
            CHECK(ms.action_contact_bone[i][0] != 0, "%s contact_bone missing", ms.action_name[i]);
        }
    }

    (void)find_action;
    /* #827: never leave cwd fixtures behind, pass or fail. */
    remove("ms_bad.motion.json");
    remove("ms_bad_hash.motion.json");
    if (fails) {
        printf("Motion sidecar tests FAILED (%d checks)\n", fails);
        return 1;
    }
    printf("Motion sidecar tests passed.\n");
    return 0;
}
