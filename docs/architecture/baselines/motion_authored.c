/* Test-only adapter: read baked scales, rows and queries; emit winners. */
#include "arena_motion.h"
#include <stdio.h>
#include <time.h>

static AMDatabase db;
static float input[AM_DIMENSIONS];

float *authored_input(void) { return input; }
void authored_reset(void) { am_init(&db); }
int authored_add(void)
{
    AMRow row = { .clip = db.count };
    for (int i = 0; i < AM_DIMENSIONS; ++i) row.feature[i] = input[i];
    return am_add(&db, &row);
}
int authored_weights(void)
{
    for (int i = 0; i < AM_DIMENSIONS; ++i) db.weight[i] = input[i];
    return am_finalize(&db);
}
void authored_scales(void)
{
    for (int i = 0; i < AM_DIMENSIONS; ++i) db.scale[i] = input[i];
}
int authored_query(void)
{
    AMQuery q;
    am_query_init(&q);
    for (int i = 0; i < AM_DIMENSIONS; ++i) q.feature[i] = input[i];
    return am_search(&db, &q);
}

#ifndef __EMSCRIPTEN__
static float queries[512][AM_DIMENSIONS];
static int winners[512];
static int vector(float *values)
{
    for (int i = 0; i < AM_DIMENSIONS; ++i)
        if (scanf("%f", &values[i]) != 1) return 0;
    return 1;
}

int main(void)
{
    authored_reset();
    int rows, count;
    float scale[AM_DIMENSIONS], weights[AM_DIMENSIONS];
    if (scanf("%d%d", &rows, &count) != 2 || rows < 1 || rows > AM_MAX_ROWS || count < 1 || count > 512 ||
        !vector(scale) || !vector(weights)) return 1;
    for (int i = 0; i < rows; ++i)
        if (!vector(input) || !authored_add()) return 1;
    for (int i = 0; i < AM_DIMENSIONS; ++i) input[i] = weights[i];
    if (!authored_weights()) return 1;
    for (int i = 0; i < AM_DIMENSIONS; ++i) input[i] = scale[i];
    authored_scales();
    for (int i = 0; i < count; ++i) if (!vector(queries[i])) return 1;
    clock_t start = clock();
    for (int i = 0; i < count; ++i) {
        for (int d = 0; d < AM_DIMENSIONS; ++d) input[d] = queries[i][d];
        winners[i] = authored_query();
    }
    printf("{\"queryMs\":%.6f,\"matches\":[", 1000.0 * (clock() - start) / CLOCKS_PER_SEC);
    for (int i = 0; i < count; ++i) printf("%s%d", i ? "," : "", winners[i]);
    puts("]}");
    return 0;
}
#endif
