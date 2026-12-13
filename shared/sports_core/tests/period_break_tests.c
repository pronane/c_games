#include "../period_break.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

/* #705: a break sequence is a schedule and some sentences, so test both. */

static PbSnapshot snap(int hg, int hp, int ag, int ap)
{
    PbSnapshot s;
    memset(&s, 0, sizeof s);
    snprintf(s.home_name, sizeof s.home_name, "Cork");
    snprintf(s.away_name, sizeof s.away_name, "Tipperary");
    s.home_goals = hg; s.home_points = hp;
    s.away_goals = ag; s.away_points = ap;
    s.home_cards[0] = 2; s.away_cards[0] = 1; s.away_cards[1] = 1;
    return s;
}

static void test_nothing_plays_to_begin_with(void)
{
    PbSequence q;
    pb_init(&q);
    assert(!pb_active(&q) && pb_done(&q));
    assert(pb_alpha(&q) == 0.0f && pb_line(&q, 0) == NULL);
}

static void test_full_time_is_longer_than_half_time(void)
{
    PbSequence a, b;
    PbSnapshot s = snap(1, 4, 0, 7);
    pb_init(&a); pb_init(&b);
    pb_begin(&a, PB_HALF_TIME, &s);
    pb_begin(&b, PB_FULL_TIME, &s);
    assert(pb_total(&a) > 0.0f && pb_total(&b) > 0.0f);
    assert(pb_total(&b) > pb_total(&a));          /* the result is what they came for */
    assert(pb_kind_name(PB_HALF_TIME)[0] != '\0');
    assert(strcmp(pb_kind_name(PB_NONE), "none") == 0);
}

static void test_the_lines_arrive_in_order(void)
{
    PbSequence q;
    PbSnapshot s = snap(1, 4, 0, 7);
    pb_init(&q);
    pb_begin(&q, PB_HALF_TIME, &s);
    /* Nothing has arrived at the first frame. */
    for (int i = 0; i < PB_BEATS; ++i) assert(pb_beat_alpha(&q, i) == 0.0f);
    assert(pb_line(&q, 0) && strcmp(pb_line(&q, 0), "HALF-TIME") == 0);

    /* Each beat becomes visible before the next one starts, and never after it. */
    float prev_start = -1.0f;
    for (int i = 0; i < PB_BEATS; ++i) {
        assert(pb_line(&q, i) != NULL);
        float t = 0.0f;
        while (!pb_beat_started(&q, i) && t < pb_total(&q)) { pb_update(&q, 0.02f); t += 0.02f; }
        assert(pb_beat_started(&q, i));
        assert(pb_beat_alpha(&q, i) >= 0.0f);
        if (i) assert(q.t > prev_start);       /* strictly later than the previous beat */
        prev_start = q.t;
    }
}

static void test_the_headline_is_computed_from_the_score(void)
{
    PbSequence q;
    PbSnapshot s = snap(1, 4, 0, 7);          /* Cork 7, Tipperary 7 */
    pb_init(&q);
    pb_begin(&q, PB_HALF_TIME, &s);
    assert(strcmp(q.headline, "Level at half-time on 7 points") == 0);
    assert(strcmp(q.note, "Second half to come") == 0);

    s = snap(2, 3, 0, 5);                      /* Cork 9, Tipperary 5: four points */
    pb_begin(&q, PB_HALF_TIME, &s);
    assert(strcmp(q.headline, "Cork lead by 4 points at half-time") == 0);

    s = snap(1, 0, 0, 1);                      /* a goal against a point: two points */
    pb_begin(&q, PB_FULL_TIME, &s);
    assert(strcmp(q.headline, "Cork lead by 2 points") == 0);
    assert(strcmp(q.note, "Cork win!") == 0);
    assert(strstr(q.home_line, "Cork") && strstr(q.home_line, "1-00"));

    s = snap(0, 6, 0, 6);                      /* level at full time */
    pb_begin(&q, PB_FULL_TIME, &s);
    assert(strcmp(q.note, "Match drawn") == 0);

    PbSnapshot nil = snap(0, 0, 0, 0);
    pb_begin(&q, PB_HALF_TIME, &nil);
    assert(strcmp(q.headline, "No score yet") == 0);
    /* snap() gives Cork two yellows and Tipperary a yellow and a black. */
    assert(strcmp(q.cards_line, "Cards   Cork Y2 B0 R0   Tipperary Y1 B1 R0") == 0);
}

static void test_a_sequence_ends_and_clears(void)
{
    PbSequence q;
    PbSnapshot s = snap(1, 4, 0, 7);
    pb_init(&q);
    pb_begin(&q, PB_FULL_TIME, &s);
    pb_update(&q, pb_total(&q) + 0.5f);
    assert(pb_done(&q));
    assert(pb_alpha(&q) == 0.0f);
    /* Whatever the kind, the beats fade with it. */
    for (int i = 0; i < PB_BEATS; ++i) assert(pb_beat_alpha(&q, i) == 0.0f);
}

static void test_a_later_break_takes_the_screen(void)
{
    PbSequence q;
    PbSnapshot s = snap(1, 4, 0, 7);
    pb_init(&q);
    pb_begin(&q, PB_HALF_TIME, &s);
    pb_update(&q, 1.0f);
    pb_begin(&q, PB_EXTRA_TIME, &s);
    assert(q.shown == 2 && q.replaced == 1 && q.t == 0.0f);
    pb_update(&q, pb_total(&q) + 1.0f);
    pb_begin(&q, PB_SHOOTOUT, &s);
    assert(q.replaced == 1 && q.shown == 3);
}

static void test_long_names_do_not_overrun_the_line(void)
{
    PbSnapshot s = snap(1, 4, 0, 7);
    memset(s.home_name, 'N', sizeof s.home_name - 1);
    s.home_name[sizeof s.home_name - 1] = '\0';
    PbSequence q;
    pb_init(&q);
    pb_begin(&q, PB_FULL_TIME, &s);
    assert(strlen(q.home_line) < PB_LINE_MAX);
    assert(q.home_line[PB_LINE_MAX - 1] == '\0');
    assert(q.title[0] != '\0');
}

int main(void)
{
    test_nothing_plays_to_begin_with();
    test_full_time_is_longer_than_half_time();
    test_the_lines_arrive_in_order();
    test_the_headline_is_computed_from_the_score();
    test_a_sequence_ends_and_clears();
    test_a_later_break_takes_the_screen();
    test_long_names_do_not_overrun_the_line();
    puts("Period-break tests passed.");
    return 0;
}
