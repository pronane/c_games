#include "contact_ik.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

static int near(float a, float b, float eps) { return fabsf(a - b) <= eps; }

int main(void)
{
    float foot[3] = { 0.11f, 0.08f, 0.34f };
    float target[3], foot2[3];
    /* Nothing to correct when the drawn body is not offset. */
    { float zero[3] = { 0, 0, 0 };
      ga_contact_ik_target(foot, zero, 0.7f, target);
      assert(near(target[0], foot[0], 1e-6f) && near(target[2], foot[2], 1e-6f)); }
    /* Kick and kickout root-path offsets, several yaws: the held foot must keep
     * its world position, so the reported residual drift is zero. */
    { float offsets[][3] = { { 0.24f, 0, 0 }, { 0, 0, -1.8f }, { 0.17f, 0, 0.11f } };
      float yaws[] = { 0.0f, 0.62f, -2.1f, 3.0f };
      for (unsigned i = 0; i < sizeof(offsets)/sizeof(offsets[0]); ++i)
          for (unsigned j = 0; j < sizeof(yaws)/sizeof(yaws[0]); ++j) {
              float drift;
              ga_contact_ik_target(foot, offsets[i], yaws[j], target);
              drift = ga_contact_ik_drift(foot, target, offsets[i], yaws[j]);
              assert(drift >= 0.0f && drift <= 1e-5f);
          } }
    /* An uncorrected foot travels exactly the offset: this is the slide the
     * correction is meant to remove, and it must be reported, not hidden. */
    { float offset[3] = { 0.24f, 0, 0 };
      assert(near(ga_contact_ik_drift(foot, foot, offset, 0.0f), 0.24f, 1e-5f));
      assert(near(ga_contact_ik_drift(foot, foot, offset, 1.5707963f), 0.24f, 1e-4f)); }
    /* Reach-limited correction is still reported honestly: a half-applied hold
     * leaves half the offset. */
    { float offset[3] = { 0.24f, 0, 0 };
      foot2[0] = foot[0] - 0.12f; foot2[1] = foot[1]; foot2[2] = foot[2];
      assert(near(ga_contact_ik_drift(foot, foot2, offset, 0.0f), 0.12f, 1e-5f)); }
    /* Plant-height weight: held on the ground, released as the foot lifts. */
    assert(near(ga_contact_ik_weight(0.08f), 1.0f, 1e-6f));
    assert(near(ga_contact_ik_weight(0.125f), 1.0f, 1e-6f));
    assert(near(ga_contact_ik_weight(0.185f), 0.0f, 1e-6f));
    assert(near(ga_contact_ik_weight(0.30f), 0.0f, 1e-6f));
    assert(ga_contact_ik_weight(0.155f) > 0.4f && ga_contact_ik_weight(0.155f) < 0.6f);
    assert(ga_contact_ik_weight(NAN) == 0.0f);
    /* Toggle: only an explicit off value disables the hold. */
    assert(ga_contact_ik_enabled_from(NULL) == 1);
    assert(ga_contact_ik_enabled_from("") == 1);
    assert(ga_contact_ik_enabled_from("0") == 1);
    assert(ga_contact_ik_enabled_from("1") == 0);
    assert(ga_contact_ik_enabled_from("on") == 0);
    puts("contact ik tests passed");
    return 0;
}
