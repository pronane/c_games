#include "motion_match.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

static MMDatabase db;
int main(void)
{
    float a[MM_DIMS] = {0}, b[MM_DIMS] = {0}, bad[MM_DIMS] = {0};
    float turn[AM_DIMENSIONS], straight[AM_DIMENSIONS], query[AM_DIMENSIONS];
    int i;
    mm_init(&db);
    assert(db.weight[8] > 0.0f && db.weight[11] > 0.0f && db.weight[17] > 0.0f && db.weight[23] > 0.0f);
    assert(!mm_finalize(&db));
    assert(mm_search(&db, 1, a) == -1);
    bad[0] = NAN;
    assert(!mm_add(&db, 0, 0, bad));
    assert(!mm_add(&db, 0, -1, a));
    b[0] = 2; b[4] = 1;
    assert(mm_add(&db, 0, 0, a));
    assert(mm_add(&db, 1, .5f, b));
    assert(mm_add(&db, 1, .6f, b));
    assert(mm_finalize(&db));
    assert(mm_search(&db, 1, b) == 1); /* stable tie */
    assert(mm_search(&db, 0, b) == 0); /* hard clip filter */
    assert(mm_search(&db, 2, b) == -1);
    assert(mm_search(&db, 1, bad) == -1);
    for (i = db.count; i < MM_MAX_ROWS; ++i) assert(mm_add(&db, 0, 0, a));
    assert(!mm_add(&db, 0, 0, a));

    /* 24-dim trajectory path + --no-trajectory-match opt-out */
    mm_init(&db);
    assert(am_build_features(turn, a, 0.0f, 3.5f, 1.4f, 1.2f, 3.2f, 1.4f, AM_NO_CONTACT));
    assert(am_build_features(straight, a, 0.0f, 6.5f, 0.0f, 0.0f, 6.5f, 0.0f, AM_NO_CONTACT));
    assert(am_build_features(query, a, 0.0f, 6.2f, 0.05f, 0.0f, 6.5f, 0.0f, AM_NO_CONTACT));
    assert(mm_add_trajectory(&db, 7, 0.1f, turn));
    assert(mm_add_trajectory(&db, 7, 0.4f, straight));
    assert(mm_finalize(&db));
    assert(mm_search_trajectory(&db, 7, query) == 1);

    mm_set_trajectory_matching(&db, 0);
    assert(db.weight[8] == 0.0f && db.weight[11] == 0.0f && db.weight[23] == 0.0f);
    assert(mm_search_trajectory(&db, 7, query) == 0); /* identical foot pose ties to row 0 */

    mm_set_trajectory_matching(&db, 1);
    assert(mm_search_trajectory(&db, 7, query) == 1);
    puts("motion matcher tests passed");
    return 0;
}
