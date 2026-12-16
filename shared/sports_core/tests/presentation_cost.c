/* What the presentation layer costs a frame (#705).
 *
 * #705 asks for the performance impact of the broadcast presentation to be measured, not
 * asserted. The drawing is the renderer's cost and the frame-time benchmarks under
 * `--bench` already cover that; what is new in #705 is the per-frame *logic*: a cut policy,
 * a replay clock, three caption schedules, and the strings they build when an event fires.
 * This measures exactly that, with the same calls in the same order the game makes them,
 * and fails if it ever becomes more than a sliver of a 60 Hz budget.
 *
 *     make -C Hurling_3d presentation-cost
 */
#define _POSIX_C_SOURCE 199309L
#include "../broadcast_director.h"
#include "../replay_presentation.h"
#include "../lower_third.h"
#include "../set_piece.h"
#include "../period_break.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#define FRAMES 200000
#define BUDGET_US_PER_FRAME 50.0   /* 0.3% of a 16.6 ms frame */

static double now_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1e6 + (double)ts.tv_nsec / 1e3;
}

static PbSnapshot snapshot(int seed)
{
    PbSnapshot s;
    memset(&s, 0, sizeof s);
    snprintf(s.home_name, sizeof s.home_name, "North Coast");
    snprintf(s.away_name, sizeof s.away_name, "River County");
    s.home_goals = seed % 3; s.home_points = seed % 12;
    s.away_goals = (seed / 3) % 2; s.away_points = (seed / 5) % 9;
    s.home_cards[0] = seed % 4; s.away_cards[1] = seed % 2;
    return s;
}

int main(void)
{
    static BcDirector director;
    static RpReplay replay;
    static LtCard card;
    static SpCeremony setPiece;
    static PbSequence period;
    bc_director_init(&director);
    rp_init(&replay);
    lt_init(&card);
    sp_init(&setPiece);
    pb_init(&period);

    const float dt = 1.0f / 60.0f;
    double t0 = now_us(), t_replay = 0.0, t_cards = 0.0;
    int cuts = 0, cards = 0, restarts = 0, breaks = 0;

    for (int frame = 0; frame < FRAMES; ++frame) {
        /* The director sees an event every 90 frames and a replay every 600. */
        BcEventKind ev = BC_EVENT_NONE;
        if (frame % 90 == 0) ev = (BcEventKind)(1 + (frame / 90) % 8);
        BcShot shot = bc_director_update(&director, ev, dt, 1);
        if (shot != BC_SHOT_PLAY && frame % 90 == 0) cuts++;

        /* Replay presentation, running for 90 frames out of every 600. */
        double a = now_us();
        if (frame % 600 < 90) {
            rp_advance(&replay, dt, 1);
            if (frame % 600 == 0) { rp_cycle_speed(&replay); rp_next_angle(&replay); rp_release_angle(&replay); }
        }
        t_replay += now_us() - a;

        /* Captions: a lower-third every 120 frames, a restart every 45. */
        a = now_us();
        lt_update(&card, dt);
        if (frame % 120 == 0) {
            char title[LT_TITLE_MAX];
            snprintf(title, sizeof title, "#%d %s", 1 + (frame / 120) % 15,
                     "McFadden");
            lt_show(&card, LT_KIND_EVENT, title, "GOAL  -  North Coast", "1-04 (7)", 0);
            cards++;
        }
        sp_update(&setPiece, dt);
        if (frame % 45 == 0) {
            sp_begin(&setPiece, (SpKind)(1 + (frame / 45) % 6), 0, "#9 Murphy");
            restarts++;
        }
        pb_update(&period, dt);
        if (frame % 900 == 0) {
            PbSnapshot s = snapshot(frame / 900);
            pb_begin(&period, PB_FULL_TIME, &s);
            breaks++;
        }
        t_cards += now_us() - a;
    }
    double total = now_us() - t0;

    double per_frame = total / (double)FRAMES;
    printf("presentation cost: %.3f us/frame over %d frames\n", per_frame, FRAMES);
    printf("  replay requested: %.3f us/frame, captions and breaks: %.3f us/frame\n",
           t_replay / (double)FRAMES, t_cards / (double)FRAMES);
    printf("  events: %d cuts, %d cards, %d restarts, %d breaks\n", cuts, cards, restarts, breaks);
    printf("  budget: %.1f us/frame (%.2f%% of a 16.6 ms frame)\n",
           BUDGET_US_PER_FRAME, BUDGET_US_PER_FRAME / 16666.0 * 100.0);
    if (per_frame > BUDGET_US_PER_FRAME) {
        printf("FAIL: presentation logic costs more than the budget\n");
        return 1;
    }
    printf("OK\n");
    return 0;
}
