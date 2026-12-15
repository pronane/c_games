/* pad_common_tests.c - #826 mapping-layer unit tests.
 *
 * Covers the raw -> processed mapping with EasySMX D-mode and X-mode
 * fixtures, stick/trigger calibration, the remap table (with conflict
 * detection), versioned persistence and the haptics event table.
 */
#include "pad_common.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static int approx(float a, float b) { return fabsf(a - b) < 1e-4f; }

/* An EasySMX in D-mode: raw buttons in Y,B,A,X,L1,R1,L2,R2,Back,Start,L3,R3
 * order, d-pad on the hat, triggers digital. */
static void easysmx_dmode(PadRawState *raw)
{
    memset(raw, 0, sizeof *raw);
    raw->present = 1;
    raw->mapped = 0;
    snprintf(raw->name, sizeof raw->name, "EasySMX D-mode");
    snprintf(raw->guid, sizeof raw->guid, "easysmx-dmode-0001");
    raw->n_axes = 4;
    raw->n_btns = 12;
    raw->n_hats = 1;
}

/* An EasySMX in X-mode: XInput mapping, buttons already in raylib enum
 * order, triggers as axes. */
static void easysmx_xmode(PadRawState *raw)
{
    memset(raw, 0, sizeof *raw);
    raw->present = 1;
    raw->mapped = 1;
    snprintf(raw->name, sizeof raw->name, "EasySMX X-mode");
    snprintf(raw->guid, sizeof raw->guid, "easysmx-xmode-0001");
    raw->n_axes = 6;
    raw->n_btns = 18;
}

static void test_default_config_is_today(void)
{
    PadConfig c;
    int i;
    pad_config_default(&c);
    assert(c.version == PAD_COMMON_VERSION);
    assert(approx(c.left.deadzone, 0.22f) && approx(c.right.deadzone, 0.22f));
    assert(approx(c.left.outer, 1.0f) && approx(c.right.outer, 1.0f));
    assert(approx(c.trigger_threshold, 0.5f));
    assert(approx(c.rumble_intensity, 1.0f) && c.rumble_enabled == 1);
    for (i = 0; i < PAD_COMMON_BTNS; i++) assert(c.bind[i] == i);
    assert(pad_config_conflicts(&c) == 0);
}

static void test_easysmx_dmode_fixture(void)
{
    PadRawState raw;
    PadConfig c;
    PadProcessed out;
    pad_config_default(&c);
    easysmx_dmode(&raw);

    /* face buttons: raw 2 = A, raw 1 = B, raw 3 = X, raw 0 = Y */
    raw.btns[2] = 1; raw.btns[1] = 1;
    raw.hats[0] = 1 | 2;                    /* hat up + right */
    raw.btns[6] = 1;                        /* digital L2 */
    raw.axes[0] = 0.9f; raw.axes[1] = -0.9f;
    pad_process(&raw, &c, &out);
    assert(out.present && !out.mapped);
    assert(out.btn[7]);                     /* A */
    assert(out.btn[6]);                     /* B */
    assert(!out.btn[8] && !out.btn[5]);     /* X, Y up */
    assert(out.btn[1] && out.btn[2]);       /* d-pad up, right from the hat */
    assert(!out.btn[3] && !out.btn[4]);
    assert(out.btn[10]);                    /* L2 */
    assert(!out.btn[12]);                   /* R2 */
    /* (0.9,-0.9) is beyond the outer radius: radial clamp to unit length */
    assert(approx(out.axis[0], 0.70711f) && approx(out.axis[1], -0.70711f));
}

static void test_easysmx_xmode_fixture(void)
{
    PadRawState raw;
    PadConfig c;
    PadProcessed out;
    pad_config_default(&c);
    easysmx_xmode(&raw);

    raw.btns[7] = 1;                        /* A in raylib order */
    raw.btns[11] = 1;                       /* R1 */
    raw.axes[4] = 0.8f;                     /* LT axis past 0.5 */
    raw.axes[5] = 0.2f;                     /* RT axis under 0.5 */
    raw.axes[2] = 1.0f;
    pad_process(&raw, &c, &out);
    assert(out.present && out.mapped);
    assert(out.btn[7] && out.btn[11]);
    assert(out.btn[10]);                    /* LT axis press feeds L2 */
    assert(!out.btn[12]);                   /* RT under threshold */
    assert(approx(out.axis[2], 1.0f));      /* right stick x full */
    assert(approx(out.axis[4], 0.8f));      /* trigger passthrough */
}

static void test_trigger_threshold_calibration(void)
{
    PadRawState raw;
    PadConfig c;
    PadProcessed out;
    pad_config_default(&c);
    c.trigger_threshold = 0.8f;
    easysmx_xmode(&raw);
    raw.axes[4] = 0.7f;
    pad_process(&raw, &c, &out);
    assert(!out.btn[10]);                   /* 0.7 < 0.8: not pressed */
    c.trigger_threshold = 0.6f;
    pad_process(&raw, &c, &out);
    assert(out.btn[10]);                    /* 0.7 > 0.6: pressed */
}

static void test_stick_calibration(void)
{
    float x, y;
    PadStickCal cal;
    cal.deadzone = 0.22f; cal.outer = 1.0f;

    x = 0.2f; y = 0.0f;
    pad_apply_stick(&x, &y, &cal);
    assert(approx(x, 0.0f) && approx(y, 0.0f));          /* inside the deadzone */

    x = 1.0f; y = 0.0f;
    pad_apply_stick(&x, &y, &cal);
    assert(approx(x, 1.0f));                              /* full deflection */

    x = 0.61f; y = 0.0f;                                  /* halfway out */
    pad_apply_stick(&x, &y, &cal);
    assert(approx(x, 0.5f));

    cal.outer = 0.8f;                                     /* outer zone trims */
    x = 1.0f; y = 0.0f;
    pad_apply_stick(&x, &y, &cal);
    assert(approx(x, 1.0f));

    cal.deadzone = 0.5f;                                  /* wide deadzone */
    x = 0.3f; y = 0.3f;                                   /* |v| = 0.424 < 0.5 */
    pad_apply_stick(&x, &y, &cal);
    assert(approx(x, 0.0f) && approx(y, 0.0f));
}

static void test_remap_swap_and_conflict(void)
{
    PadConfig c;
    PadRawState raw;
    PadProcessed out;
    int other;
    pad_config_default(&c);

    /* Give the A slot (7) the physical B button (6): the old owner swaps. */
    other = pad_config_rebind(&c, 7, 6);
    assert(other == 6);
    assert(c.bind[7] == 6 && c.bind[6] == 7);
    assert(pad_config_conflicts(&c) == 0);

    easysmx_xmode(&raw);
    raw.btns[6] = 1;                        /* physical B pressed */
    pad_process(&raw, &c, &out);
    assert(out.btn[7]);                     /* virtual A fires */
    assert(!out.btn[6]);                    /* virtual B silent */

    /* Trigger axes are valid sources too. */
    other = pad_config_rebind(&c, 5, PAD_SRC_RT_AXIS);
    assert(other == -1);
    raw.btns[6] = 0;
    raw.axes[5] = 0.9f;
    pad_process(&raw, &c, &out);
    assert(out.btn[5]);

    assert(pad_config_rebind(&c, -1, 3) == -2);
    assert(pad_config_rebind(&c, 3, PAD_SRC_COUNT) == -2);
    assert(pad_config_rebind(NULL, 3, 3) == -2);
}

static void test_config_text_roundtrip_and_migration(void)
{
    PadConfig s, t;
    char buf[600];
    pad_config_default(&s);
    snprintf(s.guid, sizeof s.guid, "easysmx-xmode-0001");
    s.left.deadzone = 0.31f;
    s.right.outer = 0.85f;
    s.trigger_threshold = 0.72f;
    s.rumble_intensity = 0.4f;
    s.rumble_enabled = 0;
    assert(pad_config_rebind(&s, 7, 6) == 6);

    assert(pad_config_save_text(&s, buf, sizeof buf) == (int)strlen(buf));
    assert(pad_config_load_text(&t, buf));
    assert(strcmp(t.guid, s.guid) == 0);
    assert(approx(t.left.deadzone, 0.31f) && approx(t.right.outer, 0.85f));
    assert(approx(t.trigger_threshold, 0.72f));
    assert(approx(t.rumble_intensity, 0.4f) && t.rumble_enabled == 0);
    assert(t.bind[7] == 6 && t.bind[6] == 7);

    /* partial / missing blobs migrate from defaults */
    assert(pad_config_load_text(&t, NULL));
    assert(approx(t.left.deadzone, 0.22f) && t.bind[7] == 7);
    assert(pad_config_load_text(&t, "pad_cfg_v1=1\ntrig=0.80\n"));
    assert(approx(t.trigger_threshold, 0.8f) && approx(t.left.deadzone, 0.22f));

    /* a hostile file cannot brick input */
    assert(pad_config_load_text(&t, "dead_l=99\nouter_l=0\ntrig=-4\nrumble=50\n"));
    assert(t.left.deadzone <= 0.9f && t.left.outer >= 0.5f);
    assert(t.trigger_threshold >= 0.0f && t.trigger_threshold <= 1.0f);
    assert(t.rumble_intensity <= 1.0f);
}

/* haptics spy */
static int g_calls;
static float g_last_strong, g_last_weak, g_last_dur;
static int g_last_slot;
static void spy_backend(void *ctx, int slot, float strong, float weak, float duration)
{
    (void)ctx;
    g_calls++;
    g_last_slot = slot;
    g_last_strong = strong;
    g_last_weak = weak;
    g_last_dur = duration;
}

static void test_haptics_table_and_dispatch(void)
{
    PadConfig c;
    int e;
    for (e = 0; e < PAD_HAPTIC_EVENT_COUNT; e++) {
        const PadHapticSpec *s = pad_haptic_spec((PadHapticEvent)e);
        assert(s && s->duration > 0.0f);
        assert(pad_haptic_event_name((PadHapticEvent)e)[0] != '\0');
        assert(strcmp(pad_haptic_event_name((PadHapticEvent)e), "?") != 0);
    }
    assert(pad_haptic_spec((PadHapticEvent)-1) == NULL);

    pad_config_default(&c);
    pad_haptic_set_backend(spy_backend, NULL);

    pad_haptic_play(&c, 1, PAD_HAPTIC_KICK_STRIKE, 1.0f);
    assert(g_calls == 1 && g_last_slot == 1);
    assert(g_last_strong > 0.0f && g_last_weak > 0.0f && g_last_dur > 0.0f);

    /* scale and master intensity apply */
    {
        float full = g_last_strong;
        pad_haptic_play(&c, 1, PAD_HAPTIC_KICK_STRIKE, 0.5f);
        assert(g_calls == 2 && approx(g_last_strong, full * 0.5f));
        c.rumble_intensity = 0.5f;
        pad_haptic_play(&c, 1, PAD_HAPTIC_KICK_STRIKE, 1.0f);
        assert(g_calls == 3 && approx(g_last_strong, full * 0.5f));
    }

    /* the off switch silences everything */
    c.rumble_enabled = 0;
    pad_haptic_play(&c, 1, PAD_HAPTIC_GOAL, 1.0f);
    assert(g_calls == 3);

    /* no backend = silent no-op */
    c.rumble_enabled = 1;
    pad_haptic_set_backend(NULL, NULL);
    pad_haptic_play(&c, 1, PAD_HAPTIC_GOAL, 1.0f);
    assert(g_calls == 3);
}

static void test_profile_store(void)
{
    PadProfileStore st;
    PadConfig a, b;
    const PadConfig *got;
    char buf[2400];

    pad_profiles_init(&st);
    pad_config_default(&a);
    snprintf(a.guid, sizeof a.guid, "easysmx-dmode-0001");
    a.left.deadzone = 0.3f;
    pad_config_default(&b);
    snprintf(b.guid, sizeof b.guid, "easysmx-xmode-0001");
    b.rumble_enabled = 0;

    assert(pad_profiles_put(&st, &a) == 0);
    assert(pad_profiles_put(&st, &b) == 1);
    assert(pad_profiles_put(&st, &a) == 0);          /* replace, not duplicate */
    assert(st.count == 2);

    got = pad_profiles_get(&st, "easysmx-dmode-0001");
    assert(got && approx(got->left.deadzone, 0.3f));
    assert(pad_profiles_get(&st, "unknown-pad") == NULL);
    assert(pad_profiles_get(&st, "") == NULL);

    assert(pad_profiles_save_text(&st, buf, sizeof buf) == (int)strlen(buf));
    {
        PadProfileStore t;
        assert(pad_profiles_load_text(&t, buf));
        assert(t.count == 2);
        got = pad_profiles_get(&t, "easysmx-xmode-0001");
        assert(got && got->rumble_enabled == 0);
        got = pad_profiles_get(&t, "easysmx-dmode-0001");
        assert(got && approx(got->left.deadzone, 0.3f));
    }
}

int main(void)
{
    test_default_config_is_today();
    test_easysmx_dmode_fixture();
    test_easysmx_xmode_fixture();
    test_trigger_threshold_calibration();
    test_stick_calibration();
    test_remap_swap_and_conflict();
    test_config_text_roundtrip_and_migration();
    test_haptics_table_and_dispatch();
    test_profile_store();
    printf("Pad mapping layer tests passed.\n");
    return 0;
}
