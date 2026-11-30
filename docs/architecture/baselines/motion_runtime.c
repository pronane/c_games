/* Benchmark-only ABI. Not linked into any client. */
#include "arena_motion.h"
#include <stdio.h>
#include <time.h>

#define ROWS 1024
#define QUERIES 2048
static AMDatabase db;
static int results[QUERIES];

static int features(float *out, int id)
{
    const float foot[8] = {0};
    return am_build_features(out, foot, id / 128.0f, 1, 0, 0, 1, 0, AM_NO_CONTACT);
}

int motion_prepare(void)
{
    am_init(&db);
    for (int i = 0; i < ROWS; ++i) {
        AMRow row = { .clip = i };
        if (!features(row.feature, i) || !am_add(&db, &row)) return 0;
    }
    return am_finalize(&db);
}

int motion_query(int id)
{
    AMQuery q;
    am_query_init(&q);
    if (!features(q.feature, id)) return -1;
    return am_search(&db, &q);
}

int motion_batch(void)
{
    for (int i = 0; i < QUERIES; ++i) results[i] = motion_query((i * 37) % ROWS);
    return QUERIES;
}

int motion_result(int i) { return i >= 0 && i < QUERIES ? results[i] : -1; }

#ifndef __EMSCRIPTEN__
int main(void)
{
    clock_t start = clock();
    if (!motion_prepare()) return 1;
    clock_t ready = clock();
    int n = motion_batch();
    clock_t end = clock();
    printf("{\"prepareMs\":%.6f,\"queryMs\":%.6f,\"matches\":[",
           1000.0 * (ready - start) / CLOCKS_PER_SEC, 1000.0 * (end - ready) / CLOCKS_PER_SEC);
    for (int i = 0; i < n; ++i) printf("%s%d", i ? "," : "", motion_result(i));
    puts("]}");
    return 0;
}
#endif
