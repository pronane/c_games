/* _POSIX_C_SOURCE: clock_gettime under -std=c99 */
#define _POSIX_C_SOURCE 199309L
/*
 * learned_match_ab.c — A/B harness: database vs learned vs hybrid matching
 * on the shared held-out scenarios (#831).
 *
 * Metrics (definitions in shared/arena_motion/LEARNED_MATCH.md):
 *   pose_err_rms      db-metric distance selected->truth row (pose+trajectory)
 *   foot_speed_mae    mean |foot-velocity dims (2,3,6,7) error| vs truth
 *   slide_excess_mps  slower-foot speed of selected minus truth (proxy)
 *   discontinuity_rms db-metric distance query->selected entry
 *   distinct_clips    unique clips selected / unique truth clips
 *   entropy_bits      Shannon entropy of the selection distribution
 *   cpu_us_median     median wall time per search (3 passes)
 *
 * Usage: learned_match_ab <scenarios.amsc> <model.amlm> [out.json]
 */
#include "learned_match.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define AB_MAX_ROWS AM_MAX_ROWS
#define AB_MAX_QUERIES 4096

typedef struct {
    int truth;
    float feature[AM_DIMENSIONS];
} AbQuery;

static unsigned rd_u32(const unsigned char *p)
{
    return (unsigned)p[0] | ((unsigned)p[1] << 8) | ((unsigned)p[2] << 16) | ((unsigned)p[3] << 24);
}

static float rd_f32(const unsigned char *p)
{
    unsigned u = rd_u32(p);
    float f;
    memcpy(&f, &u, 4);
    return f;
}

static int cmp_double(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return x < y ? -1 : (x > y ? 1 : 0);
}

static double now_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1e6 + (double)ts.tv_nsec / 1e3;
}

typedef struct {
    double pose_rms, foot_mae, slide, disc_rms;
    int distinct_sel, distinct_truth;
    double entropy_bits;
    double cpu_us;
    int picks[AB_MAX_QUERIES];
} AbMetrics;

static double db_dist(const AMDatabase *db, const float *a, const float *b)
{
    int j;
    double cost = 0;
    for (j = 0; j < AM_DIMENSIONS; ++j) {
        double d = ((double)a[j] - b[j]) / db->scale[j];
        cost += db->weight[j] * d * d;
    }
    return sqrt(cost);
}

static void evaluate(AbMetrics *out, const char *label,
                     const AMDatabase *db, const ALMModel *model, AMMatchMode mode,
                     const AbQuery *queries, int n_queries, int *clip_of_row)
{
    int i, pass;
    double *samples = (double *)malloc(sizeof(double) * (size_t)n_queries);
    double pose = 0, foot = 0, slide = 0, disc = 0;
    int *sel_clip_count = (int *)calloc((size_t)AB_MAX_ROWS, sizeof(int));
    int *truth_clip_count = (int *)calloc((size_t)AB_MAX_ROWS, sizeof(int));
    double t0, t1, times[3];

    memset(out, 0, sizeof *out);
    for (pass = 0; pass < 3; ++pass) {
        t0 = now_us();
        for (i = 0; i < n_queries; ++i) {
            AMQuery q;
            int sel;
            am_query_init(&q);
            memcpy(q.feature, queries[i].feature, sizeof q.feature);
            sel = am_search_ex(model, mode, db, &q, NULL, NULL);
            out->picks[i] = sel;
            if (pass == 0 && sel >= 0) sel_clip_count[clip_of_row[sel]]++;
            if (pass == 0) truth_clip_count[clip_of_row[queries[i].truth]]++;
        }
        t1 = now_us();
        times[pass] = (t1 - t0) / (double)(n_queries > 0 ? n_queries : 1);
    }
    qsort(times, 3, sizeof(double), cmp_double);
    out->cpu_us = times[1];

    for (i = 0; i < n_queries; ++i) {
        int sel = out->picks[i];
        int truth = queries[i].truth;
        double fs_sel, fs_truth;
        if (sel < 0) continue;
        pose += pow(db_dist(db, db->rows[sel].feature, db->rows[truth].feature), 2.0);
        disc += pow(db_dist(db, queries[i].feature, db->rows[sel].feature), 2.0);
        {
            int k;
            double e = 0;
            for (k = 0; k < 4; ++k) {
                static const int dims[4] = { 2, 3, 6, 7 };
                e += fabs((double)db->rows[sel].feature[dims[k]] - db->rows[truth].feature[dims[k]]);
            }
            foot += e / 4.0;
        }
        fs_sel = fmin(hypot(db->rows[sel].feature[2], db->rows[sel].feature[3]),
                      hypot(db->rows[sel].feature[6], db->rows[sel].feature[7]));
        fs_truth = fmin(hypot(db->rows[truth].feature[2], db->rows[truth].feature[3]),
                        hypot(db->rows[truth].feature[6], db->rows[truth].feature[7]));
        slide += fs_sel - fs_truth;
    }
    out->pose_rms = sqrt(pose / (double)(n_queries > 0 ? n_queries : 1));
    out->disc_rms = sqrt(disc / (double)(n_queries > 0 ? n_queries : 1));
    out->foot_mae = foot / (double)(n_queries > 0 ? n_queries : 1);
    out->slide = slide / (double)(n_queries > 0 ? n_queries : 1);

    {
        int c;
        double entropy = 0, total = 0;
        for (c = 0; c < AB_MAX_ROWS; ++c) {
            if (sel_clip_count[c]) {
                out->distinct_sel++;
                total += sel_clip_count[c];
            }
            if (truth_clip_count[c]) out->distinct_truth++;
        }
        for (c = 0; c < AB_MAX_ROWS; ++c) {
            if (sel_clip_count[c]) {
                double p = sel_clip_count[c] / total;
                entropy -= p * (log(p) / log(2.0));
            }
        }
        out->entropy_bits = entropy;
    }
    free(samples);
    free(sel_clip_count);
    free(truth_clip_count);
    (void)label;
}

int main(int argc, char **argv)
{
    FILE *f;
    unsigned char *buf;
    long n;
    unsigned magic, version, dims, n_rows, n_queries, n_clips;
    const unsigned char *p;
    AMDatabase db;
    ALMModel model;
    static int clip_of_row[AB_MAX_ROWS];
    static AbQuery queries[AB_MAX_QUERIES];
    AbMetrics dm, lm, hm;
    unsigned i;
    int have_model;
    const char *out_path = argc > 3 ? argv[3] : "ab_report.json";
    FILE *out;

    if (argc < 3) {
        fprintf(stderr, "usage: %s <scenarios.amsc> <model.amlm> [out.json]\n", argv[0]);
        return 2;
    }
    f = fopen(argv[1], "rb");
    if (!f) { fprintf(stderr, "cannot open %s\n", argv[1]); return 2; }
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    buf = (unsigned char *)malloc((size_t)n);
    if (!buf || fread(buf, 1, (size_t)n, f) != (size_t)n) { fprintf(stderr, "read fail\n"); return 2; }
    fclose(f);
    p = buf;
    magic = rd_u32(p); version = rd_u32(p + 4); dims = rd_u32(p + 8);
    n_rows = rd_u32(p + 12); n_queries = rd_u32(p + 16); n_clips = rd_u32(p + 20);
    p += 24;
    if (magic != 0x43534D41u || version != 1 || dims != AM_DIMENSIONS ||
        n_rows > AB_MAX_ROWS || n_queries > AB_MAX_QUERIES) {
        fprintf(stderr, "bad scenario header\n");
        return 2;
    }
    for (i = 0; i < n_clips; ++i) {
        unsigned len = *p++;
        p += len;
        p += (4 - ((len + 1) % 4)) % 4;
    }
    am_init(&db);
    for (i = 0; i < n_rows; ++i) {
        AMRow r;
        unsigned k;
        memset(&r, 0, sizeof r);
        r.clip = (int)rd_u32(p); p += 4;
        r.category = (int)rd_u32(p); p += 4;
        r.ball = (int)rd_u32(p); p += 4;
        r.action = (int)rd_u32(p); p += 4;
        r.time = rd_f32(p); p += 4;
        for (k = 0; k < AM_DIMENSIONS; ++k) { r.feature[k] = rd_f32(p); p += 4; }
        clip_of_row[i] = r.clip;
        if (!am_add(&db, &r)) { fprintf(stderr, "row %u rejected\n", i); return 2; }
    }
    if (!am_finalize(&db)) { fprintf(stderr, "finalize failed\n"); return 2; }
    for (i = 0; i < n_queries; ++i) {
        unsigned k;
        for (k = 0; k < AM_DIMENSIONS; ++k) { queries[i].feature[k] = rd_f32(p); p += 4; }
        queries[i].truth = (int)rd_u32(p); p += 16;
        if (queries[i].truth < 0 || queries[i].truth >= (int)n_rows) {
            fprintf(stderr, "query %u bad truth\n", i);
            return 2;
        }
    }
    free(buf);

    have_model = am_match_load(argv[2], &model);
    if (!have_model) fprintf(stderr, "WARNING: model refused/missing; learned/hybrid fall back to database\n");

    evaluate(&dm, "database", &db, NULL, AM_MATCH_DATABASE, queries, (int)n_queries, clip_of_row);
    evaluate(&lm, "learned", &db, have_model ? &model : NULL, AM_MATCH_LEARNED, queries, (int)n_queries, clip_of_row);
    evaluate(&hm, "hybrid", &db, have_model ? &model : NULL, AM_MATCH_HYBRID, queries, (int)n_queries, clip_of_row);

    {
        int agree = 0;
        for (i = 0; i < n_queries; ++i) if (dm.picks[i] == lm.picks[i]) agree++;
        out = fopen(out_path, "w");
        if (!out) { fprintf(stderr, "cannot write %s\n", out_path); return 2; }
        fprintf(out, "{\n \"scenarios\": \"%s\",\n \"model\": \"%s\",\n \"model_loaded\": %s,\n",
                argv[1], argv[2], have_model ? "true" : "false");
        fprintf(out, " \"rows\": %u,\n \"queries\": %u,\n \"clips\": %u,\n", n_rows, n_queries, n_clips);
        fprintf(out, " \"agreement_db_learned\": %.4f,\n", (double)agree / (double)(n_queries ? n_queries : 1));
        fprintf(out, " \"modes\": {\n");
        {
            const AbMetrics *all[3] = { &dm, &lm, &hm };
            const char *names[3] = { "database", "learned", "hybrid" };
            int mi;
            for (mi = 0; mi < 3; ++mi) {
                const AbMetrics *x = all[mi];
                fprintf(out, "  \"%s\": {\"pose_err_rms\": %.4f, \"foot_speed_mae\": %.4f, "
                        "\"slide_excess_mps\": %.4f, \"discontinuity_rms\": %.4f, "
                        "\"distinct_clips\": %d, \"distinct_truth_clips\": %d, "
                        "\"entropy_bits\": %.3f, \"cpu_us_median\": %.3f}%s\n",
                        names[mi], x->pose_rms, x->foot_mae, x->slide, x->disc_rms,
                        x->distinct_sel, x->distinct_truth, x->entropy_bits, x->cpu_us,
                        mi < 2 ? "," : "");
            }
        }
        fprintf(out, " }\n}\n");
        fclose(out);
    }
    printf("ab: rows=%u queries=%u model=%s\n", n_rows, n_queries, have_model ? "loaded" : "fallback");
    printf("            pose_err  foot_mae  slide_ex  disc_rms  clips  entropy  cpu_us\n");
    printf("database   %8.4f  %8.4f  %8.4f  %8.4f  %5d  %7.3f  %7.3f\n",
           dm.pose_rms, dm.foot_mae, dm.slide, dm.disc_rms, dm.distinct_sel, dm.entropy_bits, dm.cpu_us);
    printf("learned    %8.4f  %8.4f  %8.4f  %8.4f  %5d  %7.3f  %7.3f\n",
           lm.pose_rms, lm.foot_mae, lm.slide, lm.disc_rms, lm.distinct_sel, lm.entropy_bits, lm.cpu_us);
    printf("hybrid     %8.4f  %8.4f  %8.4f  %8.4f  %5d  %7.3f  %7.3f\n",
           hm.pose_rms, hm.foot_mae, hm.slide, hm.disc_rms, hm.distinct_sel, hm.entropy_bits, hm.cpu_us);
    return 0;
}
