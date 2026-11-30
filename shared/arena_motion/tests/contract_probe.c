/* Renderer-free probe for the common C/TS contract subset. */
#include "arena_motion.h"
#include <assert.h>
#include <stdio.h>

int main(void)
{
    static AMDatabase db;
    const float feet[8] = { .1f, .2f, .3f, .4f, .5f, .6f, .7f, .8f };
    float f[AM_DIMENSIONS], contact, missing = -1;
    AMRow row = { .category = 0 };
    AMQuery q;
    assert(am_build_features(f, feet, 1, 4, .2f, 2, 0, .5f, .3f));
    am_init(&db);
    assert(am_add(&db, &row));
    row.clip = 1;
    row.feature[9] = 3;
    assert(am_add(&db, &row));
    assert(am_finalize(&db));
    am_query_init(&q);
    q.category = 0;
    q.feature[9] = 2.8f;
    int match = am_search(&db, &q);
    q.category = 1;
    int miss = am_search(&db, &q);
    assert(am_action_time(.4f, .4f, .1f, .5f, 1, 1, &contact));
    assert(!am_action_time(0, 0, .1f, .5f, 1, 1, &missing) && missing == -1);
    printf("{\"match\":%d,\"miss\":%d,\"contact\":%.9g,\"features\":[", match, miss, contact);
    for (int i = 0; i < AM_DIMENSIONS; ++i) printf("%s%.9g", i ? "," : "", f[i]);
    puts("]}");
    return 0;
}
