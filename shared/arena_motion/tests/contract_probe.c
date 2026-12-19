/* Renderer-free probe for the common C/TS contract subset (#548 / #499). */
#include "arena_motion.h"
#include <assert.h>
#include <stdio.h>

static void print_f24(const float f[AM_DIMENSIONS])
{
    putchar('[');
    for (int i = 0; i < AM_DIMENSIONS; ++i) printf("%s%.9g", i ? "," : "", f[i]);
    putchar(']');
}

int main(void)
{
    static AMDatabase db;
    AMDatabaseStats stats;
    const float feet[8] = { .1f, .2f, .3f, .4f, .5f, .6f, .7f, .8f };
    const float zero_feet[8] = { 0 };
    float f[AM_DIMENSIONS], f_clamped[AM_DIMENSIONS], f_zero[AM_DIMENSIONS], f_neg[AM_DIMENSIONS];
    float contact, missing = -1.0f, selected_clip_time;
    const float ik_root[3] = { 0.0f, 0.9f, 0.0f };
    const float ik_target[3] = { 0.0f, 0.15f, 0.2f };
    const float ik_pole[3] = { 0.0f, 0.5f, 0.3f };
    float ik_mid[3] = { 0 }, ik_end[3] = { 0 };
    AMRow row = { .category = 0 };
    AMQuery q;
    static AMDatabase db2;
    AMRow row2 = { 0 };
    AMQuery q2;
    AMContactMatch cm_best, cm_filtered, cm_miss;

    assert(am_build_features(f, feet, 1, 4, .2f, 2, 0, .5f, .3f));
    assert(am_build_features(f_clamped, zero_feet, 0, 3, 0, 0, 3, 0, 99.0f));
    assert(am_build_features(f_zero, zero_feet, 0, 3, 0, 0, 3, 0, 0.0f));
    for (int i = 0; i < AM_DIMENSIONS; ++i) f_neg[i] = -999.0f;
    int neg_ttc_ok = am_build_features(f_neg, zero_feet, 0, 0, 0, 0, 0, 0, -0.25f);
    assert(neg_ttc_ok == 0 && f_neg[23] == -999.0f);

    am_init(&db);
    row.time = .125f;
    assert(am_add(&db, &row));
    row.clip = 1;
    row.time = .625f;
    row.feature[9] = 3;
    assert(am_add(&db, &row));
    assert(am_finalize(&db));
    assert(am_database_stats(&db, &stats));

    am_query_init(&q);
    q.category = 0;
    q.feature[9] = 2.8f;
    int match = am_search(&db, &q);
    assert(match >= 0);
    int selected_clip = db.rows[match].clip;
    float selected_entry = db.rows[match].time;
    assert(am_action_time(.2f, .4f, selected_entry, .75f, 1, 1, &selected_clip_time));
    q.category = 1;
    int miss = am_search(&db, &q);
    assert(am_action_time(.4f, .4f, .1f, .5f, 1, 1, &contact));
    assert(!am_action_time(0, 0, .1f, .5f, 1, 1, &missing) && missing == -1.0f);

    float smooth_step = am_smooth(0.2f, 1.0f, 0.05f, 0.07f);
    float smooth_guard = am_smooth(0.35f, 1.0f, -0.01f, 0.07f);
    assert(am_solve_two_bone_ik(ik_root, ik_target, ik_pole, 0.5f, 0.5f, 0.95f, ik_mid, ik_end));

    /* #692 event-synced release selection contract case */
    am_init(&db2);
    row2.time = .125f; row2.feature[23] = .30f;
    assert(am_add(&db2, &row2));
    row2.clip = 1; row2.time = .625f; row2.feature[9] = 3; row2.feature[23] = .45f;
    assert(am_add(&db2, &row2));
    assert(am_finalize(&db2));
    am_query_init(&q2); q2.feature[9] = 2.8f; q2.feature[23] = .45f;
    assert(am_search_contact_deadline(&db2, &q2, .5f, .5f, 1.8f, &cm_best) && cm_best.row == 1);
    assert(am_search_contact_deadline(&db2, &q2, .22f, .5f, 1.8f, &cm_filtered) && cm_filtered.row == 0);
    assert(am_search_contact_deadline(&db2, &q2, 1.2f, .5f, 1.8f, &cm_miss) && cm_miss.row == -1);

    printf("{\"api_version\":%u,\"feature_schema_version\":%u,\"dimensions\":%d,"
           "\"no_contact\":%.9g,\"stats\":{\"count\":%d,\"ready\":%d},"
           "\"match\":%d,\"miss\":%d,\"selected_clip\":%d,\"selected_entry\":%.9g,\"selected_clip_time\":%.9g,\"contact\":%.9g,\"invalid_contact\":%.9g,"
           "\"neg_ttc_ok\":%d,\"smooth_step\":%.9g,\"smooth_guard\":%.9g,"
           "\"ik_mid\":[%.9g,%.9g,%.9g],\"ik_end\":[%.9g,%.9g,%.9g],"
           "\"features\":",
           stats.api_version, stats.schema_version, AM_DIMENSIONS,
           (double)AM_NO_CONTACT, stats.count, stats.ready,
           match, miss, selected_clip, selected_entry, selected_clip_time, contact, missing, neg_ttc_ok, smooth_step, smooth_guard,
           ik_mid[0], ik_mid[1], ik_mid[2], ik_end[0], ik_end[1], ik_end[2]);
    print_f24(f);
    printf(",\"clamped_features\":");
    print_f24(f_clamped);
    printf(",\"zero_ttc_features\":");
    print_f24(f_zero);
    printf(",\"contact_deadline\":{\"best\":%d,\"best_entry\":%.9g,\"best_contact\":%.9g,"
           "\"best_rate\":%.9g,\"filtered\":%d,\"filtered_entry\":%.9g,\"filtered_contact\":%.9g,"
           "\"filtered_rate\":%.9g,\"miss\":%d}",
           cm_best.row, (double)cm_best.entry_s, (double)cm_best.contact_s, (double)cm_best.rate,
           cm_filtered.row, (double)cm_filtered.entry_s, (double)cm_filtered.contact_s, (double)cm_filtered.rate,
           cm_miss.row);
    puts("}");
    return 0;
}
