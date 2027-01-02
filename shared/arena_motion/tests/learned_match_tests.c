/*
 * learned_match_tests.c — #831 shared learned-matcher contract.
 *
 * Pins: DATABASE parity with am_search_if, missing/invalid-model fallback,
 * fixed-point determinism, filter/predicate admission in every mode,
 * insertion-order tie-breaks, and the training-licence gate.
 */
#include "learned_match.h"

#include <float.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails = 0;

static void check(int cond, const char *what)
{
    if (!cond) { printf("FAIL: %s\n", what); fails++; }
}

/* ---- model file writer (pins the "AML1" little-endian format) ----------- */

static void put_u32(FILE *f, unsigned v)
{
    unsigned char b[4] = { (unsigned char)v, (unsigned char)(v >> 8),
                           (unsigned char)(v >> 16), (unsigned char)(v >> 24) };
    fwrite(b, 1, 4, f);
}

static void put_i32(FILE *f, int v)
{
    put_u32(f, (unsigned)v);
}

static void write_model(const char *path, const int *L, const int *scales, const char *licence)
{
    FILE *f = fopen(path, "wb");
    int i;
    put_u32(f, ALM_MAGIC); put_u32(f, ALM_VERSION); put_u32(f, ALM_DIMS); put_u32(f, 0);
    for (i = 0; i < ALM_DIMS; ++i) put_i32(f, scales ? scales[i] : 65536);
    for (i = 0; i < ALM_DIMS * ALM_DIMS; ++i) put_i32(f, L ? L[i] : 0);
    {
        unsigned char sha[32];
        memset(sha, 0, sizeof sha);
        fwrite(sha, 1, 32, f);
    }
    {
        char buf[480];
        memset(buf, 0, sizeof buf);
        strcpy(buf, "learned_match_tests");
        strncpy(buf + 64, "self-test", 255);
        strncpy(buf + 64 + 256, licence, 127);
        strncpy(buf + 64 + 256 + 128, "1970-01-01T00:00:00Z", 31);
        fwrite(buf, 1, sizeof buf, f);
    }
    fclose(f);
}

/* ---- helpers ----------------------------------------------------------- */

static void fill_row(AMRow *r, int clip, float base)
{
    int i;
    memset(r, 0, sizeof *r);
    r->clip = clip; r->category = 0; r->ball = 0; r->action = 0; r->time = base;
    for (i = 0; i < AM_DIMENSIONS; ++i) r->feature[i] = base + (float)i * 0.01f;
}

static void query_like(AMQuery *q, const AMRow *r)
{
    am_query_init(q);
    memcpy(q->feature, r->feature, sizeof q->feature);
}

static int pred_block_second(const AMRow *row, void *ctx)
{
    (void)ctx;
    return row->clip != 2; /* reject anything tagged clip 2 */
}

int main(void)
{
    AMDatabase db;
    AMRow r;
    AMQuery q;
    ALMModel model;
    int L[ALM_DIMS * ALM_DIMS];
    int scales[ALM_DIMS];
    int i, idx_db, idx_ex;

    for (i = 0; i < ALM_DIMS; ++i) scales[i] = 1 << 30;  /* Q16 multiplier 16384x */

    /* small database: rows 0..2 (clip 0/1/2), row 3 = clip 2 (pred-filtered) */
    am_init(&db);
    fill_row(&r, 0, 0.0f); check(am_add(&db, &r), "add row 0");
    fill_row(&r, 1, 0.5f); check(am_add(&db, &r), "add row 1");
    fill_row(&r, 2, 1.0f); check(am_add(&db, &r), "add row 2");
    fill_row(&r, 2, 1.0f); check(am_add(&db, &r), "add row 3 (duplicate of 2)");
    check(am_finalize(&db), "finalize");

    /* 1. fallback: LEARNED without a model == am_search_if, model unused */
    am_match_set_mode(AM_MATCH_LEARNED);
    check(am_match_get_mode() == AM_MATCH_LEARNED, "mode setter");
    check(!am_match_using_model(NULL), "no model -> not using");
    fill_row(&r, 0, 1.0f);
    query_like(&q, &r);
    idx_db = am_search_if(&db, &q, NULL, NULL);
    idx_ex = am_search_ex(NULL, AM_MATCH_LEARNED, &db, &q, NULL, NULL);
    check(idx_ex == idx_db, "LEARNED without model falls back to database result");

    /* 2. DATABASE mode with a model == am_search_if (regression parity) */
    memset(L, 0, sizeof L);
    write_model("learned_match_test.amlm", L, scales, "CLEARED: self-test");
    check(am_match_load("learned_match_test.amlm", &model), "load valid model");
    check(model.valid && am_match_using_model(&model), "model ready in LEARNED mode");
    idx_ex = am_search_ex(&model, AM_MATCH_DATABASE, &db, &q, NULL, NULL);
    check(idx_ex == idx_db, "DATABASE mode == am_search_if");

    /* 3. tie-break: identical rows resolve to the earliest inserted.
     * Identity metric (diagonal L) gives rows 2 and 3 equal minimum cost. */
    for (i = 0; i < ALM_DIMS; ++i) L[i * ALM_DIMS + i] = 32767;
    write_model("learned_match_test.amlm", L, scales, "CLEARED: self-test");
    check(am_match_load("learned_match_test.amlm", &model), "reload identity model");
    fill_row(&r, 0, 2.0f);
    query_like(&q, &r);
    check(am_search_ex(&model, AM_MATCH_LEARNED, &db, &q, NULL, NULL) == 2,
          "LEARNED tie-break picks first of equals (row 2, not 3)");
    check(am_search_ex(&model, AM_MATCH_HYBRID, &db, &q, NULL, NULL) == 2,
          "HYBRID tie-break picks first of equals");

    /* 4. determinism / bit-stability: repeated and re-loaded costs identical */
    {
        float qa[AM_DIMENSIONS], ra[AM_DIMENSIONS];
        int64_t c1, c2, c3;
        ALMModel again;
        for (i = 0; i < AM_DIMENSIONS; ++i) { qa[i] = 0.37f * (float)i; ra[i] = -0.11f * (float)(i + 1); }
        c1 = am_match_cost(&model, qa, ra);
        c2 = am_match_cost(&model, qa, ra);
        check(c1 == c2, "cost is bit-stable across calls");
        check(am_match_load("learned_match_test.amlm", &again), "reload model");
        c3 = am_match_cost(&again, qa, ra);
        check(c1 == c3, "cost identical after reload");
        qa[0] = 1e30f; ra[0] = -1e30f;
        check(am_match_cost(&model, qa, ra) == am_match_cost(&again, qa, ra),
              "extreme inputs clamp deterministically");
    }

    /* 5. Saturate before rounding so out-of-range lround inputs cannot
     * change the sign of a quantized dimension across C libraries. */
    {
        int L2[ALM_DIMS * ALM_DIMS] = {0};
        int scales2[ALM_DIMS];
        float q2[ALM_DIMS] = {0}, r2[ALM_DIMS] = {0};
        int64_t d0 = INT64_C(1) << 22;
        int64_t d1 = INT64_C(1) << 22;
        int64_t y0, y1, expected;
        for (i = 0; i < ALM_DIMS; ++i) scales2[i] = 65536;
        scales2[0] = 1 << 30;
        L2[0] = 32767;
        L2[ALM_DIMS] = 16384;
        L2[ALM_DIMS + 1] = 1;
        write_model("learned_match_extreme.amlm", L2, scales2, "CLEARED: self-test");
        check(am_match_load("learned_match_extreme.amlm", &model), "load extreme-input model");
        q2[0] = FLT_MAX;
        r2[0] = -FLT_MAX;
        q2[1] = (float)d1;
        y0 = ((int64_t)L2[0] * d0) >> 16;
        y1 = ((int64_t)L2[ALM_DIMS] * d0 + (int64_t)L2[ALM_DIMS + 1] * d1) >> 16;
        expected = y0 * y0 + y1 * y1;
        check(am_match_cost(&model, q2, r2) == expected,
              "large finite inputs saturate before rounding");
        remove("learned_match_extreme.amlm");
    }

    /* 6. licence gate: non-cleared training data is refused */
    write_model("learned_match_bad.amlm", L, scales, "PROPRIETARY: not cleared");
    check(!am_match_load("learned_match_bad.amlm", &model), "licence gate refuses model");
    check(!model.valid && !am_match_using_model(&model), "refused model stays invalid");
    idx_ex = am_search_ex(&model, AM_MATCH_LEARNED, &db, &q, NULL, NULL);
    check(idx_ex == am_search_if(&db, &q, NULL, NULL), "refused model -> database fallback");
    remove("learned_match_bad.amlm");

    /* 7. filters + predicates hold in every mode */
    {
        int got;
        AMQuery q2;
        fill_row(&r, 2, 1.0f);
        query_like(&q2, &r); /* nearest rows are clip 2 (pred-rejected) */
        got = am_search_ex(&model, AM_MATCH_LEARNED, &db, &q2, pred_block_second, NULL);
        check(got == 0 || got == 1, "LEARNED respects predicate (no clip-2 row)");
        got = am_search_ex(&model, AM_MATCH_HYBRID, &db, &q2, pred_block_second, NULL);
        check(got == 0 || got == 1, "HYBRID respects predicate");
        q2.clip = 1; /* hard filter */
        got = am_search_ex(&model, AM_MATCH_LEARNED, &db, &q2, NULL, NULL);
        check(got == 1, "LEARNED respects clip filter");
        got = am_search_ex(&model, AM_MATCH_HYBRID, &db, &q2, NULL, NULL);
        check(got == 1, "HYBRID respects clip filter");
    }

    /* 8. learned ranking can diverge from database ranking (the mode matters).
     * L weighs only dim 0 (pose); the database weight dominates dim 23 (ttc).
     * Row 0 matches the query's pose but not its ttc; row 1 the opposite. */
    {
        int L2[ALM_DIMS * ALM_DIMS];
        AMRow ra[3];
        AMQuery q2;
        int got;
        memset(L2, 0, sizeof L2);
        L2[0] = 32767;
        write_model("learned_match_test2.amlm", L2, scales, "CLEARED: self-test");
        {
            ALMModel m2;
            check(am_match_load("learned_match_test2.amlm", &m2), "load dim0 model");
            am_init(&db);
            fill_row(&ra[0], 0, 0.0f);  ra[0].feature[0] = 0.70f; ra[0].feature[23] = 0.10f;
            fill_row(&ra[1], 1, 0.0f);  ra[1].feature[0] = 3.00f; ra[1].feature[23] = 0.85f;
            fill_row(&ra[2], 2, 0.0f);  ra[2].feature[0] = 1.50f; ra[2].feature[23] = 0.50f;
            for (i = 0; i < 3; ++i) check(am_add(&db, &ra[i]), "add diverge row");
            check(am_finalize(&db), "finalize diverge db");
            memset(&q2, 0, sizeof q2);
            am_query_init(&q2);
            memcpy(q2.feature, ra[2].feature, sizeof q2.feature);
            q2.feature[0] = 0.75f;
            q2.feature[23] = 0.90f;
            got = am_search_ex(&m2, AM_MATCH_LEARNED, &db, &q2, NULL, NULL);
            check(got == 0, "LEARNED ranks by the learned metric (row 0: pose match)");
            got = am_search_ex(&m2, AM_MATCH_DATABASE, &db, &q2, NULL, NULL);
            check(got == 1, "DATABASE ranks by hand-tuned weights (row 1: ttc match)");
            got = am_search_ex(&m2, AM_MATCH_HYBRID, &db, &q2, NULL, NULL);
            check(got == 0 || got == 1, "HYBRID returns a valid row");
            remove("learned_match_test2.amlm");
        }
    }

    /* 9. corrupt file rejected */
    {
        FILE *f = fopen("learned_match_junk.amlm", "wb");
        fputs("not a model at all", f);
        fclose(f);
        check(!am_match_load("learned_match_junk.amlm", &model), "junk file refused");
        check(!am_match_load("learned_match_missing.amlm", &model), "missing file refused");
        remove("learned_match_junk.amlm");
    }

    remove("learned_match_test.amlm");
    am_match_set_mode(AM_MATCH_DATABASE);
    if (fails) { printf("learned_match_tests: %d failures\n", fails); return 1; }
    printf("learned_match_tests: all ok\n");
    return 0;
}
