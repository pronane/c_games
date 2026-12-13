#include "../set_piece.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

/* #705: the set-piece caption is a duration and a name, so test those. */

static void test_nothing_is_shown_to_begin_with(void)
{
    SpCeremony sp;
    sp_init(&sp);
    assert(!sp_active(&sp));
    assert(sp_alpha(&sp) == 0.0f);
    assert(sp_progress(&sp) == 0.0f);
    sp_update(&sp, 5.0f);
    assert(!sp_active(&sp) && sp.shown == 0);
}

static void test_every_kind_has_a_hold_and_a_name(void)
{
    float prev = 0.0f;
    for (int k = SP_PUCK_OUT; k < SP_COUNT; ++k) {
        float h = sp_hold_for((SpKind)k);
        assert(h > 0.0f);
        assert(strcmp(sp_name((SpKind)k), "none") != 0);
        assert(sp_title((SpKind)k)[0] != '\0');
        (void)prev;
        prev = h;
    }
    /* A penalty is the longest: the taker walks up to it. */
    assert(sp_hold_for(SP_PENALTY) > sp_hold_for(SP_FREE));
    assert(sp_hold_for(SP_PENALTY) > sp_hold_for(SP_PUCK_OUT));
    assert(sp_hold_for(SP_NONE) == 0.0f);
}

static void test_the_caption_fades_in_holds_and_leaves(void)
{
    SpCeremony sp;
    sp_init(&sp);
    sp_begin(&sp, SP_65, 1, "#9 Murphy");
    assert(sp_active(&sp) && sp.shown == 1);
    assert(fabsf(sp_alpha(&sp)) < 1e-5f);
    assert(strcmp(sp.taker, "#9 Murphy") == 0 && sp.team == 1);

    sp_update(&sp, sp.hold * 0.1f);            /* inside the fade in */
    assert(sp_alpha(&sp) > 0.0f && sp_alpha(&sp) < 1.0f);
    sp_update(&sp, sp.hold * 0.4f);            /* the middle */
    assert(fabsf(sp_alpha(&sp) - 1.0f) < 1e-5f);
    sp_update(&sp, sp.hold * 0.4f);            /* fading out */
    assert(sp_alpha(&sp) < 1.0f);
    sp_update(&sp, sp.hold);                   /* gone by itself */
    assert(!sp_active(&sp));
    assert(sp_alpha(&sp) == 0.0f);
}

static void test_the_ball_struck_ends_it_early_but_never_late(void)
{
    SpCeremony sp;
    sp_init(&sp);
    sp_begin(&sp, SP_PENALTY, 0, "#7 Hayes");
    sp_update(&sp, 0.5f);
    sp_end(&sp);
    assert(!sp_active(&sp));
    assert(sp_alpha(&sp) == 0.0f);
    /* An over-long hold is never used to keep a struck ball on the screen. */
    sp_begin_held(&sp, SP_SIDELINE, 0, "", 0.1f);
    sp_update(&sp, 0.2f);
    assert(!sp_active(&sp));
}

static void test_a_new_set_piece_takes_the_screen_over(void)
{
    SpCeremony sp;
    sp_init(&sp);
    sp_begin(&sp, SP_FREE, 0, "#3 Doyle");
    sp_update(&sp, 0.6f);
    sp_begin(&sp, SP_THROW_IN, 1, "");
    assert(sp.shown == 2 && sp.replaced == 1);
    assert(sp.t == 0.0f && sp.kind == SP_THROW_IN && sp.team == 1);
    assert(sp.taker[0] == '\0');
    /* Not counted as a replacement once the first one has run out. */
    sp_update(&sp, sp.hold + 1.0f);
    sp_begin(&sp, SP_PUCK_OUT, 0, NULL);
    assert(sp.replaced == 1 && sp.shown == 3);
}

static void test_an_over_long_name_is_cut_to_fit(void)
{
    SpCeremony sp;
    char big[128];
    memset(big, 'B', sizeof big - 1);
    big[sizeof big - 1] = '\0';
    sp_init(&sp);
    sp_begin(&sp, SP_FREE, 0, big);
    assert(strlen(sp.taker) < SP_TAKER_MAX);
    assert(sp.taker[SP_TAKER_MAX - 1] == '\0');
}

static void test_the_caption_never_runs_backwards(void)
{
    SpCeremony sp;
    sp_init(&sp);
    sp_begin(&sp, SP_PUCK_OUT, 0, "#1 Keeper");
    sp_update(&sp, 0.4f);
    float t = sp.t, p = sp_progress(&sp);
    sp_update(&sp, -3.0f);
    assert(sp.t == t && sp_progress(&sp) == p);
    assert(sp_progress(&sp) >= 0.0f && sp_progress(&sp) <= 1.0f);
}

int main(void)
{
    test_nothing_is_shown_to_begin_with();
    test_every_kind_has_a_hold_and_a_name();
    test_the_caption_fades_in_holds_and_leaves();
    test_the_ball_struck_ends_it_early_but_never_late();
    test_a_new_set_piece_takes_the_screen_over();
    test_an_over_long_name_is_cut_to_fit();
    test_the_caption_never_runs_backwards();
    puts("Set-piece tests passed.");
    return 0;
}
