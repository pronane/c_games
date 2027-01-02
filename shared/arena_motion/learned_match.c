/*
 * learned_match.c — fixed-point learned transition cost (#831).
 *
 * Score path is integer-only after quantization: IEEE-754 binary64 is used
 * once per dimension to quantize the float difference (bit-stable on every
 * target platform), then all accumulation is int64. Ties break by insertion
 * order exactly like am_search_if. No dynamic allocation, no globals in the
 * score path, no external ML runtime.
 */
#include "learned_match.h"

#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ALM_D_CLAMP (1 << 22)
#define ALM_COST_CAP (INT64_C(0x3FFFFFFFFFFFFFFF))

static AMMatchMode g_mode = AM_MATCH_DATABASE;

/* ---- little-endian scalar reads (portable across host endianness) -------- */

static uint32_t alm_u32(const unsigned char *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int32_t alm_i32(const unsigned char *p)
{
    return (int32_t)alm_u32(p);
}

int am_match_load(const char *path, ALMModel *model)
{
    FILE *f;
    unsigned char head[16], *body;
    long n;
    size_t got;
    int i, ok = 1;
    const size_t body_len = (size_t)ALM_DIMS * 4 + (size_t)ALM_DIMS * ALM_DIMS * 4 + 32 +
                            64 + 256 + 128 + 32;

    if (!model) return 0;
    memset(model, 0, sizeof(*model));
    if (!path) return 0;
    f = fopen(path, "rb");
    if (!f) return 0;
    if (fread(head, 1, sizeof head, f) != sizeof head) { fclose(f); return 0; }
    if (alm_u32(head) != ALM_MAGIC || alm_u32(head + 4) != ALM_VERSION ||
        alm_u32(head + 8) != ALM_DIMS) { fclose(f); return 0; }
    body = (unsigned char *)malloc(body_len);
    if (!body) { fclose(f); return 0; }
    got = fread(body, 1, body_len, f);
    n = (long)ftell(f);
    fclose(f);
    if (got != body_len) { free(body); return 0; }

    {
        const unsigned char *p = body;
        for (i = 0; i < ALM_DIMS; ++i) {
            model->in_scale_q16[i] = alm_i32(p + i * 4);
            if (model->in_scale_q16[i] <= 0) ok = 0;
        }
        p += ALM_DIMS * 4;
        for (i = 0; i < ALM_DIMS * ALM_DIMS; ++i) model->L[i] = alm_i32(p + i * 4);
        p += ALM_DIMS * ALM_DIMS * 4;
        memcpy(model->weights_sha256, p, 32);
        p += 32;
        memcpy(model->trainer, p, 64);
        model->trainer[63] = 0;
        p += 64;
        memcpy(model->training_data, p, 256);
        model->training_data[255] = 0;
        p += 256;
        memcpy(model->training_licence, p, 128);
        model->training_licence[127] = 0;
        p += 128;
        memcpy(model->created_utc, p, 32);
        model->created_utc[31] = 0;
    }
    free(body);
    (void)n;
    /* licence gate: only models trained on cleared data may load (#831) */
    if (strncmp(model->training_licence, "CLEARED:", 8) != 0) ok = 0;
    if (model->trainer[0] == 0) ok = 0;
    if (!ok) { memset(model, 0, sizeof(*model)); return 0; }
    model->valid = 1;
    return 1;
}

int64_t am_match_cost(const ALMModel *model, const float query[ALM_DIMS],
                      const float row[ALM_DIMS])
{
    int32_t d[ALM_DIMS];
    int64_t cost = 0;
    int i, k;

    if (!model || !model->valid || !query || !row) return ALM_COST_CAP;
    for (k = 0; k < ALM_DIMS; ++k) {
        double diff = (double)query[k] - (double)row[k];
        double scaled;
        long q;
        if (!isfinite(diff)) return ALM_COST_CAP;
        scaled = diff * ((double)model->in_scale_q16[k] / 65536.0);
        if (!isfinite(scaled)) return ALM_COST_CAP;
        if (scaled >= ALM_D_CLAMP) q = ALM_D_CLAMP;
        else if (scaled <= -ALM_D_CLAMP) q = -ALM_D_CLAMP;
        else q = lround(scaled);
        d[k] = (int32_t)q;
    }
    for (i = 0; i < ALM_DIMS; ++i) {
        int64_t y = 0;
        int64_t sq;
        for (k = 0; k <= i; ++k) y += (int64_t)model->L[i * ALM_DIMS + k] * d[k];
        y >>= 16;
        sq = y * y;
        if (cost > ALM_COST_CAP - sq) return ALM_COST_CAP;
        cost += sq;
    }
    return cost;
}

void am_match_set_mode(AMMatchMode mode)
{
    if (mode < AM_MATCH_DATABASE || mode > AM_MATCH_HYBRID) return;
    g_mode = mode;
}

AMMatchMode am_match_get_mode(void)
{
    return g_mode;
}

int am_match_using_model(const ALMModel *model)
{
    return model && model->valid && g_mode != AM_MATCH_DATABASE;
}

/* database cost of one row, same formula as am_search_if */
static double alm_db_cost(const AMDatabase *db, const AMQuery *q, int i)
{
    int j;
    double cost = 0;
    for (j = 0; j < AM_DIMENSIONS; ++j) {
        double d = ((double)q->feature[j] - db->rows[i].feature[j]) / db->scale[j];
        cost += db->weight[j] * d * d;
    }
    return cost;
}

static int alm_admits(const AMDatabase *db, const AMQuery *q,
                      AMRowPredicate predicate, void *context, int i)
{
    const AMRow *r = &db->rows[i];
    return !((q->clip != AM_ANY && q->clip != r->clip) ||
             (q->category != AM_ANY && q->category != r->category) ||
             (q->ball != AM_ANY && q->ball != r->ball) ||
             (q->action != AM_ANY && q->action != r->action) ||
             (predicate && !predicate(r, context)));
}

int am_search_ex(const ALMModel *model, AMMatchMode mode, const AMDatabase *db,
                 const AMQuery *query, AMRowPredicate predicate, void *context)
{
    int i, j, best = -1;

    if (!db || !query || !db->ready || db->count <= 0 || db->count > AM_MAX_ROWS) return -1;
    for (j = 0; j < AM_DIMENSIONS; ++j)
        if (!isfinite(query->feature[j]) || !isfinite(db->scale[j]) || db->scale[j] <= 0 ||
            !isfinite(db->weight[j]) || db->weight[j] < 0) return -1;

    if (mode == AM_MATCH_DATABASE || !model || !model->valid)
        return am_search_if(db, query, predicate, context);

    if (mode == AM_MATCH_LEARNED) {
        int64_t best_cost = ALM_COST_CAP;
        for (i = 0; i < db->count; ++i) {
            int64_t c;
            if (!alm_admits(db, query, predicate, context, i)) continue;
            c = am_match_cost(model, query->feature, db->rows[i].feature);
            if (c < best_cost) { best_cost = c; best = i; }
        }
        return best;
    }

    /* AM_MATCH_HYBRID: database top-K (partial selection, O(n*K)), then
     * learned re-rank among the K best database candidates */
    {
        double k_cost[ALM_HYBRID_TOP_K];
        int k_idx[ALM_HYBRID_TOP_K];
        int n_ok = 0;
        int64_t best_cost = ALM_COST_CAP;
        for (i = 0; i < db->count; ++i) {
            double c;
            int slot = 0, pos;
            if (!alm_admits(db, query, predicate, context, i)) continue;
            c = alm_db_cost(db, query, i);
            if (n_ok < ALM_HYBRID_TOP_K) {
                pos = n_ok++;
            } else if (c < k_cost[n_ok - 1] ||
                       (c == k_cost[n_ok - 1] && i < k_idx[n_ok - 1])) {
                pos = n_ok - 1;
            } else {
                continue;
            }
            for (slot = pos; slot > 0; --slot) {
                if (k_cost[slot - 1] < c || (k_cost[slot - 1] == c && k_idx[slot - 1] < i)) break;
                k_cost[slot] = k_cost[slot - 1];
                k_idx[slot] = k_idx[slot - 1];
            }
            k_cost[slot] = c;
            k_idx[slot] = i;
        }
        for (i = 0; i < n_ok; ++i) {
            int64_t c = am_match_cost(model, query->feature, db->rows[k_idx[i]].feature);
            if (c < best_cost) { best_cost = c; best = k_idx[i]; }
        }
        return best;
    }
}
