/* Test-only adapter: read baked scales, rows and queries; emit winners. */
#include "arena_motion.h"
#include <stdio.h>
#include <time.h>

static AMDatabase db;
static AMQuery queries[512];
static int winners[512];
static int vector(float *values)
{
    for (int i = 0; i < AM_DIMENSIONS; ++i)
        if (scanf("%f", &values[i]) != 1) return 0;
    return 1;
}

int main(void)
{
    am_init(&db);
    int rows, count;
    float scale[AM_DIMENSIONS];
    if (scanf("%d%d", &rows, &count) != 2 || rows < 1 || rows > AM_MAX_ROWS || count < 1 || count > 512 ||
        !vector(scale) || !vector(db.weight)) return 1;
    for (int i = 0; i < rows; ++i) {
        AMRow row = { .clip = i };
        if (!vector(row.feature) || !am_add(&db, &row)) return 1;
    }
    if (!am_finalize(&db)) return 1;
    for (int i = 0; i < AM_DIMENSIONS; ++i) db.scale[i] = scale[i];
    for (int i = 0; i < count; ++i) {
        am_query_init(&queries[i]);
        if (!vector(queries[i].feature)) return 1;
    }
    clock_t start = clock();
    for (int i = 0; i < count; ++i) winners[i] = am_search(&db, &queries[i]);
    printf("{\"queryMs\":%.6f,\"matches\":[", 1000.0 * (clock() - start) / CLOCKS_PER_SEC);
    for (int i = 0; i < count; ++i) printf("%s%d", i ? "," : "", winners[i]);
    puts("]}");
    return 0;
}
