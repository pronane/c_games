/* Headless grip-contact regression (#829).
 *
 * The catch samples are finger-bone positions from gaelic_player.glb clip
 * "catch", with the ball at the wrist-midpoint the renderer used to draw.
 * On that placement the thumb bone is about 1.1 cm inside a size-5 ball.
 * The solve must leave every joint on or outside the leather, within
 * GRIP_CONTACT_TOLERANCE_M. A hold seed that is already clear must not move.
 */
#include "grip_contact.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int failures;

static void expect(int cond, const char *msg)
{
    if (!cond) {
        fprintf(stderr, "FAIL %s\n", msg);
        failures++;
    }
}

/* catch at 0.70, ball at the old wrist-midpoint hold. Worst bone gap -0.0113 m. */
static const float catch_close_palm[3] = {0.00000f, -0.01500f, -0.03000f};
static const float catch_close_normal[3] = {0.f, 0.f, 1.f};
static const float catch_close_joints[90] = {
     0.13099f, 0.04527f, 0.03506f,  0.12329f, 0.05834f, 0.05925f,
     0.10836f, 0.06577f, 0.07897f,  0.13730f, 0.01766f, 0.04166f,
     0.13195f, 0.02840f, 0.07741f,  0.11519f, 0.03392f, 0.10149f,
     0.13777f,-0.00465f, 0.04106f,  0.13205f,-0.00018f, 0.07333f,
     0.11945f, 0.00192f, 0.09741f,  0.13128f,-0.02717f, 0.03739f,
     0.12541f,-0.03050f, 0.05965f,  0.11733f,-0.03263f, 0.07472f,
     0.12554f, 0.02371f,-0.03322f,  0.10847f, 0.04822f,-0.01655f,
     0.08591f, 0.07456f, 0.00390f, -0.08334f, 0.03774f, 0.10072f,
    -0.06480f, 0.04680f, 0.12046f, -0.04184f, 0.05175f, 0.13122f,
    -0.08853f, 0.01034f, 0.10896f, -0.06983f, 0.01620f, 0.14118f,
    -0.04485f, 0.01769f, 0.15745f, -0.09103f,-0.01183f, 0.10829f,
    -0.07057f,-0.01181f, 0.13427f, -0.04814f,-0.01358f, 0.14967f,
    -0.08855f,-0.03455f, 0.10190f, -0.07362f,-0.03748f, 0.11950f,
    -0.05927f,-0.03944f, 0.12882f, -0.10877f, 0.01914f, 0.03620f,
    -0.08670f, 0.04507f, 0.03937f, -0.05389f, 0.06590f, 0.04990f,
};

/* catch at 1.00. Worst bone gap before the solve -0.0108 m. */
static const float catch_finish_palm[3] = {0.00000f, -0.01500f, -0.03000f};
static const float catch_finish_normal[3] = {0.f, 0.f, 1.f};
static const float catch_finish_joints[90] = {
     0.11909f, 0.02823f, 0.06605f,  0.10760f, 0.03965f, 0.08957f,
     0.08957f, 0.04647f, 0.10675f,  0.12215f,-0.00029f, 0.07077f,
     0.11052f, 0.00755f, 0.10578f,  0.08972f, 0.01225f, 0.12666f,
     0.12129f,-0.02242f, 0.06791f,  0.10958f,-0.02044f, 0.09878f,
     0.09262f,-0.01950f, 0.12010f,  0.11421f,-0.04389f, 0.06071f,
     0.10383f,-0.04872f, 0.08096f,  0.09281f,-0.05153f, 0.09389f,
     0.12590f, 0.01353f,-0.00390f,  0.10750f, 0.03776f, 0.01170f,
     0.08309f, 0.06394f, 0.03014f, -0.10364f, 0.03232f, 0.08587f,
    -0.08876f, 0.03801f, 0.10957f, -0.06807f, 0.04004f, 0.12490f,
    -0.11213f, 0.00484f, 0.09013f, -0.09974f, 0.00624f, 0.12572f,
    -0.07838f, 0.00417f, 0.14646f, -0.11590f,-0.01690f, 0.08672f,
    -0.10095f,-0.02089f, 0.11595f, -0.08213f,-0.02590f, 0.13502f,
    -0.11372f,-0.03908f, 0.07861f, -0.10274f,-0.04481f, 0.09831f,
    -0.09065f,-0.04879f, 0.10991f, -0.11715f, 0.02170f, 0.01615f,
    -0.09447f, 0.04530f, 0.02607f, -0.06305f, 0.06228f, 0.04466f,
};

static void check_clip(const char *name, const float *palm, const float *normal,
                       const float *src, int njoints, float radius, float clearance)
{
    float joints[90];
    float ball[3] = {0.0f, 0.0f, 0.0f};
    float before, after;
    int n_fingers = njoints / 3;
    memcpy(joints, src, sizeof(float) * (size_t)njoints * 3);
    before = grip_contact_min_distance(ball, joints, njoints) - radius;
    expect(before < -GRIP_CONTACT_TOLERANCE_M, "catch clip must start inside the ball");
    after = grip_contact_solve(ball, radius, clearance, palm, normal, joints, n_fingers, 1);
    expect(after >= radius + clearance - GRIP_CONTACT_TOLERANCE_M, "solve clears the leather");
    expect(grip_contact_min_distance(ball, joints, njoints) >= radius - GRIP_CONTACT_TOLERANCE_M,
           "no joint remains inside the ball");
    printf("grip_contact %s before_gap=%.4f after_gap=%.4f\n",
           name, before, after - radius);
}

static void check_hold_seed_unchanged(void)
{
    /* A cradle that already clears the ball must keep its centre. */
    float palm[3] = {0.0f, 0.0f, 0.05f};
    float normal[3] = {0.0f, 0.0f, 1.0f};
    float ball[3] = {0.0f, 0.05f, 0.20f};
    float joints[9] = {
        0.16f, 0.05f, 0.20f,
        0.00f, 0.18f, 0.20f,
        0.00f, 0.05f, 0.38f
    };
    float before0 = ball[0], before1 = ball[1], before2 = ball[2];
    float gap = grip_contact_solve(ball, 0.11f, 0.012f, palm, normal, joints, 1, 1);
    expect(gap > 0.13f, "hold joints stay outside");
    expect(fabsf(ball[0] - before0) < 1.0e-5f && fabsf(ball[1] - before1) < 1.0e-5f &&
           fabsf(ball[2] - before2) < 1.0e-5f, "clear hold does not move the ball");
    printf("grip_contact hold_seed unchanged gap=%.4f\n", gap - 0.11f);
}

static void check_curl_clamp(void)
{
    /* Tip curled through the centre. The clamp puts the chain on the sphere
     * without letting the base jump. */
    float ball[3] = {0.0f, 0.0f, 0.0f};
    float joints[9] = {
        0.16f, 0.00f, 0.02f,
        0.08f, 0.02f, 0.01f,
        0.02f, 0.01f, 0.00f
    };
    float base0 = joints[0], base1 = joints[1], base2 = joints[2];
    float gap = grip_contact_clamp_curl(ball, 0.11f, 0.012f, joints, 1, GRIP_CONTACT_MAX_CURL_SCALE);
    expect(gap >= 0.11f + 0.012f - GRIP_CONTACT_TOLERANCE_M, "curl clamp clears the tip");
    expect(fabsf(joints[0] - base0) < 0.04f && fabsf(joints[1] - base1) < 0.04f &&
           fabsf(joints[2] - base2) < 0.04f, "curl clamp keeps the knuckle near its start");
    printf("grip_contact curl_clamp gap=%.4f\n", gap - 0.11f);
}

static void check_sliotar_hand(void)
{
    /* Hurling 18-joint hand: the bone used to be the sliotar centre. Seating
     * the ball one radius off the palm leaves the hand outside the leather. */
    float palm[3] = {0.10f, 0.90f, 0.20f};
    float normal[3] = {0.0f, 0.05f, 1.0f};
    float ball[3] = {palm[0], palm[1], palm[2]};
    float gap = grip_contact_place_ball(ball, 0.0365f, 0.012f, palm, normal, NULL, 0, 0);
    float dx = ball[0] - palm[0], dy = ball[1] - palm[1], dz = ball[2] - palm[2];
    float dist = sqrtf(dx * dx + dy * dy + dz * dz);
    expect(fabsf(gap - (0.0365f + 0.012f)) < 1.0e-4f, "sliotar seats on the palm");
    expect(dist >= 0.0365f + 0.012f - GRIP_CONTACT_TOLERANCE_M, "hand bone is outside the sliotar");
    printf("grip_contact sliotar hand_gap=%.4f\n", dist - 0.0365f);
}

int main(void)
{
    check_clip("catch_close", catch_close_palm, catch_close_normal, catch_close_joints, 30, 0.11f, 0.012f);
    check_clip("catch_finish", catch_finish_palm, catch_finish_normal, catch_finish_joints, 30, 0.11f, 0.012f);
    check_hold_seed_unchanged();
    check_curl_clamp();
    check_sliotar_hand();
    if (failures) {
        fprintf(stderr, "grip_contact_tests: %d failed\n", failures);
        return 1;
    }
    puts("grip_contact_tests passed");
    return 0;
}
