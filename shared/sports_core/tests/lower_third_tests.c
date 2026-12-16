#include "../lower_third.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

/* #705: the lower-third envelope, tested as the timing rule it is. */

static void test_an_empty_card_draws_nothing(void)
{
    LtCard c;
    lt_init(&c);
    assert(c.kind == LT_KIND_NONE);
    assert(lt_envelope(&c) == 0.0f);
    assert(!lt_visible(&c));
    lt_update(&c, 10.0f);
    assert(c.kind == LT_KIND_NONE && c.shown == 0);
}

static void test_the_envelope_slides_holds_and_leaves(void)
{
    LtCard c;
    lt_init(&c);
    lt_show(&c, LT_KIND_PLAYER, "#9 Murphy", "Half-forward", "Cork", 0);
    assert(c.shown == 1 && c.t == 0.0f);
    assert(lt_envelope(&c) == 0.0f);            /* starts off screen */
    assert(lt_visible(&c));

    lt_update(&c, c.in * 0.5f);
    assert(fabsf(lt_envelope(&c) - 0.5f) < 1e-4f);

    lt_update(&c, c.in * 0.5f);                 /* fully in */
    assert(fabsf(lt_envelope(&c) - 1.0f) < 1e-4f);

    lt_update(&c, c.hold);                      /* held */
    assert(fabsf(lt_envelope(&c) - 1.0f) < 1e-4f);

    lt_update(&c, c.out * 0.5f);                /* halfway out */
    assert(fabsf(lt_envelope(&c) - 0.5f) < 1e-4f);

    lt_update(&c, c.out * 0.5f + 0.01f);        /* gone, and the content with it */
    assert(c.kind == LT_KIND_NONE);
    assert(c.title[0] == '\0' && c.subtitle[0] == '\0' && c.footer[0] == '\0');
    assert(lt_envelope(&c) == 0.0f);
}

static void test_the_envelope_is_monotonic_in_every_phase(void)
{
    LtCard c;
    lt_init(&c);
    lt_show(&c, LT_KIND_EVENT, "GOAL", "Cork 1-04", "65'", 0);
    float prev = lt_envelope(&c);
    float t = 0.0f;
    int phaseUp = 1;
    while (t < lt_lifetime(&c)) {
        float e = lt_envelope(&c);
        if (e < prev - 1e-6f) phaseUp = 0;   /* never rises again after falling */
        if (e > prev + 1e-6f) assert(phaseUp); /* and never falls before it stops rising */
        prev = e;
        lt_update(&c, 1.0f / 60.0f);
        t += 1.0f / 60.0f;
    }
    assert(c.kind == LT_KIND_NONE);
}

static void test_a_new_card_takes_the_screen_over(void)
{
    LtCard c;
    lt_init(&c);
    lt_show(&c, LT_KIND_PLAYER, "#4 Kelly", "Full-back", "Tipperary", 1);
    lt_update(&c, 1.0f);
    assert(lt_envelope(&c) == 1.0f);
    lt_show(&c, LT_KIND_EVENT, "#4 Kelly", "YELLOW CARD", "Tipperary", 1);
    assert(c.shown == 2 && c.interrupted == 1);
    assert(c.t == 0.0f && lt_envelope(&c) == 0.0f);
    assert(strcmp(c.title, "#4 Kelly") == 0 && strcmp(c.subtitle, "YELLOW CARD") == 0);
    /* A card that interrupts nothing is not counted as an interruption. */
    lt_update(&c, lt_lifetime(&c) + 1.0f);
    lt_show(&c, LT_KIND_EVENT, "#12 Doyle", "SUBSTITUTION", "Cork", 0);
    assert(c.interrupted == 1 && c.shown == 3);
}

static void test_over_long_text_truncates_instead_of_overflowing(void)
{
    LtCard c;
    lt_init(&c);
    char big[512];
    memset(big, 'A', sizeof big - 1);
    big[sizeof big - 1] = '\0';
    lt_show(&c, LT_KIND_PLAYER, big, big, big, 0);
    assert(strlen(c.title) < LT_TITLE_MAX);
    assert(strlen(c.subtitle) < LT_SUBTITLE_MAX);
    assert(strlen(c.footer) < LT_FOOTER_MAX);
    assert(c.title[LT_TITLE_MAX - 1] == '\0');
    /* A null string is an empty field, not a crash. */
    lt_show(&c, LT_KIND_PLAYER, NULL, NULL, NULL, 0);
    assert(c.title[0] == '\0' && c.subtitle[0] == '\0' && c.footer[0] == '\0');
}

static void test_time_only_moves_forward(void)
{
    LtCard c;
    lt_init(&c);
    lt_show(&c, LT_KIND_PLAYER, "#9 Murphy", "Half-forward", "Cork", 0);
    lt_update(&c, 1.0f);
    float t = c.t;
    lt_update(&c, -5.0f);
    assert(c.t == t);
    for (int k = 0; k < LT_KIND_COUNT; ++k) assert(lt_kind_name((LtKind)k) != NULL);
}

int main(void)
{
    test_an_empty_card_draws_nothing();
    test_the_envelope_slides_holds_and_leaves();
    test_the_envelope_is_monotonic_in_every_phase();
    test_a_new_card_takes_the_screen_over();
    test_over_long_text_truncates_instead_of_overflowing();
    test_time_only_moves_forward();
    puts("Lower-third tests passed.");
    return 0;
}
