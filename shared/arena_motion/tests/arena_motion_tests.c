#include "../arena_motion.h"
#include <assert.h>
#include <math.h>
#include <float.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static AMDatabase db;
static int near(float a, float b) { return fabsf(a-b) < 1e-5f; }

static void features(void)
{
    float f[AM_DIMENSIONS], foot[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    assert(am_build_features(f, foot, 0, 2, 0, 0, 2, 0, AM_NO_CONTACT));
    assert(f[0] == 1 && f[7] == 8 && f[9] == 2);
    assert(near(f[12], .4f) && near(f[14], .8f) && near(f[16], 1.2f));
    assert(near(f[17], 0) && near(f[18], 1) && near(f[23], AM_NO_CONTACT));
    assert(am_build_features(f, foot, 0, 0, 0, 0, 0, 1, .3f));
    assert(near(f[17], sinf(.2f)) && near(f[18], cosf(.2f)) && near(f[23], .3f));
    foot[1] = NAN;
    assert(!am_build_features(f, foot, 0, 0, 0, 0, 0, 0, 1));
    foot[1] = 2;
    assert(!am_build_features(f, foot, 0, 0, 0, 0, 0, 0, -1));
}

static void matching(void)
{
    float foot[8] = {0}; AMRow r; AMQuery q; int i;
    am_init(&db); memset(&r, 0, sizeof(r));
    r.clip = 10; r.category = 1; r.ball = 1; r.action = 1;
    assert(am_build_features(r.feature, foot, 0, 1, 0, 0, 1, 0, .3f));
    assert(am_add(&db, &r));
    r.clip = 11; r.action = 2;
    assert(am_build_features(r.feature, foot, 0, 5, 0, 0, 5, 0, .1f));
    assert(am_add(&db, &r));
    r.clip = 12; r.ball = 2;
    assert(am_add(&db, &r)); /* identical motion but incompatible ball */
    assert(am_finalize(&db));
    am_query_init(&q); q.category = 1; q.ball = 1; q.action = 2;
    assert(am_build_features(q.feature, foot, 0, 5, 0, 0, 5, 0, .1f));
    assert(am_search(&db, &q) == 1);
    q.ball = 2; assert(am_search(&db, &q) == 2);
    q.action = 1; assert(am_search(&db, &q) == -1);
    q.action = AM_ANY; q.ball = 1; q.clip = 10;
    assert(am_search(&db, &q) == 0); /* explicit clip always wins */
    q.clip = AM_ANY;
    assert(am_search(&db, &q) == 1); /* trajectory/contact decide */
    q.feature[0] = NAN; assert(am_search(&db, &q) == -1);
    q.feature[0] = 0;
    r.clip = 13; assert(am_add(&db, &r));
    assert(am_search(&db, &q) == -1); /* mutation invalidates normalization */
    assert(am_finalize(&db));
    for (i = db.count; i < AM_MAX_ROWS; ++i) assert(am_add(&db, &r));
    assert(!am_add(&db, &r));
    r.action = AM_ANY; assert(!am_add(&db, &r));
}

static int match_clip(const AMRow *row, void *context)
{
    return row->clip == *(const int *)context;
}

/* Verify the documented lifecycle and borrowed-predicate behavior. */
static void database_contract(void)
{
    AMRow row = {0}; AMQuery query; int clip = 7;
    float old_scale;
    am_init(NULL); am_query_init(NULL);
    am_init(&db);
    assert(!am_finalize(&db));
    row.clip = clip;
    assert(am_add(&db, &row));
    row.clip = 9; /* add copied the caller's row */
    assert(am_finalize(&db));
    am_query_init(&query);
    assert(query.clip == AM_ANY && query.category == AM_ANY &&
           query.ball == AM_ANY && query.action == AM_ANY);
    assert(am_search_if(&db, &query, match_clip, &clip) == 0);
    clip = 9;
    assert(am_search_if(&db, &query, match_clip, &clip) == -1);
    assert(am_search_if(&db, &query, NULL, NULL) == 0);
    row.feature[0] = NAN;
    assert(!am_add(&db, &row));
    assert(db.count == 1 && db.ready && db.rows[0].clip == 7);
    old_scale = db.scale[0];
    db.weight[1] = -1;
    assert(!am_finalize(&db));
    assert(!db.ready && db.scale[0] == old_scale);
    am_init(&db);
    assert(db.count == 0 && !db.ready);
}

static void timing(void)
{
    float t = -1;
    assert(am_action_time(0, .4f, .1f, .5f, 1, 1, &t) && near(t, .1f));
    assert(am_action_time(.2f, .4f, .1f, .5f, 1, 1, &t) && near(t, .3f));
    assert(am_action_time(.4f, .4f, .1f, .5f, 1, 1, &t) && near(t, .5f));
    assert(am_action_time(.6f, .4f, .1f, .5f, 1, 1, &t) && near(t, .7f));
    assert(am_action_time(2, .4f, .1f, .5f, 1, 1, &t) && near(t, 1));
    assert(am_action_time(FLT_MAX, FLT_MIN, .1f, .5f, FLT_MAX, 1, &t) && near(t, 1));
    assert(!am_action_time(0, 0, .1f, .5f, 1, 1, &t));
    assert(!am_action_time(0, 1, .6f, .5f, 1, 1, &t));
    assert(!am_action_time(0, 1, .1f, .5f, 1, .4f, &t));
    t = 42;
    assert(!am_action_time(-1, 1, 0, .5f, 1, 1, &t) && t == 42);
    assert(!am_action_time(0, 1, 0, .5f, -1, 1, &t) && t == 42);
    assert(!am_action_time(0, 1, 0, NAN, 1, 1, &t) && t == 42);
    assert(am_action_time(1, 1, .5f, .5f, 0, 1, &t) && t == .5f);
    assert(am_action_time(10, 1, .5f, .5f, 0, 1, &t) && t == .5f);
    assert(!am_action_time(0, 1, 0, .5f, 1, 1, NULL));
}
static void smoothing(void)
{
    float x = 0, y = 0;
    for (int i = 0; i < 30; ++i) x = am_smooth(x, 1, 1.f/30.f, .08f);
    for (int i = 0; i < 60; ++i) y = am_smooth(y, 1, 1.f/60.f, .08f);
    assert(near(x, y) && x >= 0 && x <= 1);
    x = am_smooth(0, 1, .05f, .08f);
    y = am_smooth(am_smooth(0, 1, .02f, .08f), 1, .03f, .08f);
    assert(near(x, y));
    assert(am_smooth(.3f, 1, -1, .1f) == .3f);
    assert(am_smooth(.3f, 1, 1, 0) == .3f);
    assert(am_smooth(.3f, NAN, 1, 1) == .3f);
    assert(isfinite(am_smooth(FLT_MAX, -FLT_MAX, FLT_MAX, FLT_MIN)));
}
static void gait_direction(void)
{
    /* A low foot travels toward the back in a forward-time gait, then swings
     * forwards while high; reverse the sequence to make a backwards gait. */
    float forward[16] = {0, .3f, 0, .2f, 0, .1f, 0, 0, 0, -.1f, .2f, -.2f, .2f, 0, .2f, .2f};
    float backward[16];
    for (int i = 0; i < 8; ++i) { backward[2*i] = forward[2*(7-i)]; backward[2*i+1] = forward[2*(7-i)+1]; }
    assert(am_gait_reverse(forward, forward, 8) == 0);
    assert(am_gait_reverse(backward, backward, 8) == 1);
    assert(am_gait_reverse(forward, forward, 7) == -1);
    assert(am_gait_reverse(NULL, forward, 8) == -1);
    forward[1] = NAN; assert(am_gait_reverse(forward, forward, 8) == -1);
}
static void loop_advance(void)
{
    float a = .1f, b = .1f;
    for (int i = 0; i < 30; ++i) a = am_loop_advance(a, 1.f/30, 1.2f, .8f);
    for (int i = 0; i < 60; ++i) b = am_loop_advance(b, 1.f/60, 1.2f, .8f);
    assert(fabsf(a-b) < .0001f);
    assert(fabsf(a-.5f) < .0001f);
    assert(am_loop_advance(.2f, -1, 1, 1) == .2f);
    assert(am_loop_advance(.2f, 1, 1, 0) == .2f);
}
static void correction_ramp(void)
{
    assert(am_smoothstep(-1) == 0 && am_smoothstep(2) == 1);
    assert(am_smoothstep(NAN) == 0);
    assert(fabsf(am_smoothstep(.5f)-.5f) < .00001f);
    assert(am_smoothstep(.25f) < am_smoothstep(.75f));
}
static void arm_profile(void)
{
    float arm[12], leg[12], centre, radius, gain;
    for (int i = 0; i < 12; ++i) { leg[i] = sinf(i * 6.2831853f/12); arm[i] = .05f*leg[i]; }
    gain = am_arm_swing_profile(arm, leg, 12, &centre, &radius);
    assert(gain > .9f && fabsf(centre) < .0001f && radius > .9f);
    for (int i = 0; i < 12; ++i) arm[i] = .2f*leg[i];
    assert(am_arm_swing_profile(arm, leg, 12, &centre, &radius) == 0);
    for (int i = 0; i < 12; ++i) arm[i] = -.05f*leg[i];
    assert(am_arm_swing_profile(arm, leg, 12, &centre, &radius) == 0);
    arm[0] = NAN;
    assert(am_arm_swing_profile(arm, leg, 12, &centre, &radius) == 0);
    assert(am_arm_swing_profile(NULL, leg, 12, &centre, &radius) == 0);
}
static void still_rotation(void)
{
    float q[48] = {0};
    for (int i=0;i<12;i++) q[4*i+3] = (i%2) ? -1.f : 1.f;
    assert(am_rotation_stillness(q, 12) > .99f);
    q[4] = sinf(.15f); q[7] = cosf(.15f);
    assert(am_rotation_stillness(q, 12) == 0);
    q[0] = NAN; assert(am_rotation_stillness(q, 12) == 0);
    assert(fabsf(am_bounded_rotation_weight(.5f,.2f,1)-.4f) < 1e-6f);
    assert(am_bounded_rotation_weight(0,.2f,1) == 0);
    assert(am_bounded_rotation_weight(.5f,.2f,NAN) == 0);
}
static void contact_drift(void)
{
    AMContactDrift a, b;
    am_contact_drift_reset(&a); am_contact_drift_reset(&b);
    for (int i = 0; i <= 30; ++i) am_contact_drift_sample(&a, 3.f*i/30, 4.f*i/30, 1.f/30, 1);
    for (int i = 0; i <= 60; ++i) am_contact_drift_sample(&b, 3.f*i/60, 4.f*i/60, 1.f/60, 1);
    assert(a.intervals == 30 && b.intervals == 60);
    assert(fabs(a.distance/a.seconds - 5) < .0001 && fabs(b.distance/b.seconds - 5) < .0001);
    am_contact_drift_sample(&a, 100, 100, .1f, 0);
    am_contact_drift_sample(&a, 200, 200, .1f, 1); /* no swing-to-contact interval */
    assert(a.intervals == 30);
    am_contact_drift_sample(&a, NAN, 0, .1f, 1);
    am_contact_drift_sample(&a, 0, 0, .1f, 1); /* invalid sample breaks continuity */
    assert(a.intervals == 30);
    am_contact_drift_sample(&a, 0, 0, 0, 1);
    am_contact_drift_sample(&a, 0, 0, .1f, 1);
    assert(a.intervals == 30);
    am_contact_drift_reset(&a); assert(a.intervals == 0 && a.seconds == 0 && a.distance == 0);
    am_contact_drift_sample(NULL, 0, 0, 1, 1); am_contact_drift_reset(NULL);
}
static void direction_angle(void)
{
    float x[3] = {1,0,0}, y[3] = {0,1,0}, z[3] = {0,0,0}, angle = 7;
    assert(am_direction_angle(x,y,&angle) && fabsf(angle-1.5707963f) < 1e-6f);
    assert(am_direction_angle(x,x,&angle) && angle == 0);
    assert(!am_direction_angle(x,z,&angle) && angle == 0);
    y[1] = NAN; assert(!am_direction_angle(x,y,&angle));
    assert(!am_direction_angle(NULL,x,&angle)); assert(!am_direction_angle(x,x,NULL));
}
static void mirrored_rotation(void)
{
    float q[4]={.2f,.3f,.4f,.5f}, a[4], b[4], zero[4]={0};
    assert(am_mirror_rotation_x(q,a)); assert(a[0]>0 && a[1]<0 && a[2]<0 && a[3]>0);
    assert(am_mirror_rotation_x(a,b));
    for (int i=0;i<4;++i) assert(fabsf(b[i]-q[i]/sqrtf(.54f))<.00001f);
    assert(am_mirror_rotation_x(a,a));
    assert(!am_mirror_rotation_x(zero,a)); q[0]=NAN; assert(!am_mirror_rotation_x(q,a));
    assert(!am_mirror_rotation_x(NULL,a)); assert(!am_mirror_rotation_x(b,NULL));
}
static void local_rotation(void)
{
    float q[4]={0,0,0,1}, axis[3]={2,0,0}, out[4], zero[3]={0};
    assert(am_rotation_compose_local(q,axis,1,out));
    assert(fabsf(out[0]-sinf(.5f))<1e-6f && fabsf(out[3]-cosf(.5f))<1e-6f);
    assert(am_rotation_compose_local(out,axis,-1,out) && fabsf(out[0])<1e-6f && fabsf(out[3]-1)<1e-6f);
    assert(!am_rotation_compose_local(q,zero,1,out)); assert(!am_rotation_compose_local(q,axis,NAN,out));
    assert(!am_rotation_compose_local(NULL,axis,1,out));
}
static void rotation_distance(void)
{
    float a[4]={0,0,0,1}, b[4]={0,0,0,-1}, c[4]={sinf(.25f),0,0,cosf(.25f)}, z[4]={0};
    float angle=7;
    assert(am_rotation_distance(a,b,&angle) && angle<1e-6f);
    assert(am_rotation_distance(a,c,&angle) && fabsf(angle-.5f)<1e-6f);
    assert(!am_rotation_distance(a,z,&angle) && fabsf(angle-.5f)<1e-6f);
    assert(!am_rotation_distance(NULL,c,&angle)); c[0]=NAN; assert(!am_rotation_distance(a,c,&angle));
}
static void guarded_fade(void)
{
    float a=0,b=0;
    for (int i=0;i<3;i++) a=am_guarded_fade(a,1,1.f/30,.2f);
    for (int i=0;i<6;i++) b=am_guarded_fade(b,1,1.f/60,.2f);
    assert(fabsf(a-b)<1e-6f && fabsf(a-.5f)<1e-6f);
    assert(am_guarded_fade(1,0,1.f/60,.2f)==0);
    assert(am_guarded_fade(1,1,-1,.2f)==0);
    assert(am_guarded_fade(NAN,1,1,.2f)==0);
    assert(am_guarded_fade(0,1,1,0)==0);
    assert(am_guarded_fade(0,1,1,.2f)==1);
}
static void rigid_rebase(void)
{
    float oldp[3]={1,0,0}, newp[3]={4,5,6}, cp[3]={2,0,0}, out[3]={7,7,7};
    float id[4]={0,0,0,1}, q[4]={0,0,.70710678f,.70710678f}, rot[4]={0}, bad[4]={0};
    assert(am_rebase_rigid_pose(oldp,id,newp,q,cp,id,out,rot));
    assert(near(out[0],4) && near(out[1],6) && near(out[2],6));
    assert(near(rot[2],q[2]) && near(rot[3],q[3]));
    assert(am_rebase_rigid_pose(newp,q,oldp,id,out,rot,out,rot));
    assert(near(out[0],2) && near(out[1],0) && near(out[2],0));
    assert(near(rot[2],0) && near(rot[3],1));
    out[0]=7; rot[0]=7;
    assert(!am_rebase_rigid_pose(oldp,bad,newp,id,cp,id,out,rot) && out[0]==7 && rot[0]==7);
    cp[0]=NAN; assert(!am_rebase_rigid_pose(oldp,id,newp,id,cp,id,out,rot));
}
static void action_step_events(void)
{
    int flags = 99;
    assert(am_action_step_events(.8f,.9f,.9f,.95f,&flags) && flags == AM_STEP_EVENT);
    assert(am_action_step_events(.8f,1.f,.9f,.95f,&flags) && flags == (AM_STEP_EVENT | AM_STEP_END));
    assert(am_action_step_events(.9f,.95f,.9f,.95f,&flags) && flags == AM_STEP_END);
    assert(am_action_step_events(.95f,1.f,.9f,.95f,&flags) && flags == 0);
    assert(am_action_step_events(0,1,0,1,&flags) && flags == AM_STEP_END);
    assert(am_action_step_events(0,1,1,1,&flags) && flags == (AM_STEP_EVENT | AM_STEP_END));
    assert(am_action_step_events(.5f,.5f,.5f,1,&flags) && flags == 0);
    flags = 42;
    assert(!am_action_step_events(1,0,.9f,.95f,&flags) && flags == 42);
    assert(!am_action_step_events(0,1,NAN,.95f,&flags) && flags == 42);
    assert(!am_action_step_events(0,1,1,.95f,&flags) && flags == 42);
    assert(!am_action_step_events(0,1,.9f,.95f,NULL));
}
static void gait_counter_twist(void)
{
    assert(am_gait_counter_twist(0.0f, 0.3f, 0.14f) == 0.0f);
    assert(near(am_gait_counter_twist(0.3f, 0.3f, 0.14f), 0.14f));
    assert(near(am_gait_counter_twist(-0.5f, 0.3f, 0.14f), -0.14f));
    assert(am_gait_counter_twist(0.15f, 0.3f, 0.14f) > 0.0f &&
           am_gait_counter_twist(0.15f, 0.3f, 0.14f) < 0.14f);
    assert(am_gait_counter_twist(NAN, 0.3f, 0.14f) == 0.0f);
    assert(am_gait_counter_twist(0.2f, 0.0f, 0.14f) == 0.0f);
    assert(am_gait_counter_twist(0.2f, 0.3f, -0.1f) == 0.0f);
}
static void manifest_contact_metadata_ingestion(void)
{
    AMDatabase *db = (AMDatabase *)calloc(1, sizeof(AMDatabase));
    AMRow pass_row = {0}, idle_row = {0};
    AMQuery q;
    float clip_t = 0.0f;
    assert(db != NULL);

    am_init(db);
    pass_row.clip = 1; pass_row.category = 2; pass_row.ball = 1; pass_row.action = 10;
    pass_row.time = 0.42f;
    pass_row.feature[23] = 0.42f;
    idle_row.clip = 0; idle_row.category = 0; idle_row.ball = 0; idle_row.action = 0;
    idle_row.time = 0.0f;
    idle_row.feature[23] = AM_NO_CONTACT;
    assert(am_add(db, &pass_row) == 1);
    assert(am_add(db, &idle_row) == 1);
    assert(am_finalize(db) == 1);

    am_query_init(&q);
    q.category = 2; q.ball = 1; q.action = 10;
    q.feature[23] = 0.42f;
    assert(am_search(db, &q) == 0);
    assert(am_action_time(0.21f, 0.42f, 0.0f, 0.42f, 1.0f, 1.40f, &clip_t) == 1);
    assert(near(clip_t, 0.21f));
    free(db);
}
static void database_stats_and_versioning(void)
{
    AMDatabase *d = (AMDatabase *)calloc(1, sizeof(AMDatabase));
    AMDatabaseStats st;
    AMRow r = {0};
    assert(d != NULL);
    am_init(d);
    assert(am_database_stats(d, &st) && st.api_version == AM_API_VERSION &&
           st.schema_version == AM_FEATURE_SCHEMA_VERSION && st.count == 0 && !st.ready);
    assert(am_add(d, &r) && am_finalize(d));
    assert(am_database_stats(d, &st) && st.ready && st.count == 1 &&
           st.min_scale > 0.0f && st.max_scale >= st.min_scale &&
           st.memory_bytes == sizeof(*d));
    assert(!am_database_stats(NULL, &st) && !am_database_stats(d, NULL));
    st.count = -10; d->scale[1] = NAN;
    assert(!am_database_stats(d, &st) && st.count == 1 && st.api_version == AM_API_VERSION);
    free(d);
}

static void inertialisation_transitions(void)
{
    AMInertialState s30 = {0}, s60 = {0}, s120 = {0};
    AMInertialQuat q = {0};
    float v30 = 0.0f, v60 = 0.0f, v120 = 0.0f;
    float q_src[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    /* Opposite-hemisphere equivalent sign to verify shortest-path handling */
    float q_dst[4] = {0.0f, -sinf(0.4f), 0.0f, -cosf(0.4f)};
    float q_out[4] = {0};
    float ang_vel[3] = {0.0f, 0.5f, 0.0f};
    float dist = 99.0f;
    int i;

    assert(am_inertial_start(&s30, 0.0f, 2.0f, 1.0f, 0.0f));
    assert(am_inertial_start(&s60, 0.0f, 2.0f, 1.0f, 0.0f));
    assert(am_inertial_start(&s120, 0.0f, 2.0f, 1.0f, 0.0f));
    for (i = 0; i < 6; ++i) assert(am_inertial_advance(&s30, 1.0f, 1.0f / 30.0f, 0.10f, &v30));
    for (i = 0; i < 12; ++i) assert(am_inertial_advance(&s60, 1.0f, 1.0f / 60.0f, 0.10f, &v60));
    for (i = 0; i < 24; ++i) assert(am_inertial_advance(&s120, 1.0f, 1.0f / 120.0f, 0.10f, &v120));
    assert(fabsf(v30 - v60) < 1e-4f && fabsf(v60 - v120) < 1e-4f);
    assert(fabsf(v60 - 1.0f) < 0.35f);

    /* Interruption mid-blend stays continuous and converges to new target */
    assert(am_inertial_start(&s60, v60, s60.velocity, 2.5f, 0.0f));
    for (i = 0; i < 75; ++i) assert(am_inertial_advance(&s60, 2.5f, 1.0f / 60.0f, 0.08f, &v60));
    assert(fabsf(v60 - 2.5f) < 1e-3f && !s60.active);

    /* Quaternion shortest-path inertialisation converges cleanly */
    assert(am_inertial_quat_start(&q, q_src, q_dst, ang_vel));
    for (i = 0; i < 60; ++i) assert(am_inertial_quat_advance(&q, q_dst, 1.0f / 60.0f, 0.07f, q_out));
    assert(am_rotation_distance(q_out, q_dst, &dist) && dist < 1e-2f);

    /* Invalid / NaN inputs fail closed */
    assert(!am_inertial_start(&s30, NAN, 0, 1, 0));
    assert(!am_inertial_advance(&s30, 1, -0.01f, 0.1f, &v30));
    assert(!am_inertial_advance(&s30, 1, 0.01f, 0.0f, &v30));
    assert(!am_inertial_quat_advance(&q, q_dst, NAN, 0.1f, q_out));

    /* Documented reset and failure semantics, not a blanket finiteness claim. */
    s30.active = 1; s30.offset = NAN; s30.velocity = 1; v30 = 42;
    assert(am_inertial_advance(&s30, 3, .1f, .1f, &v30));
    assert(v30 == 3 && !s30.active && s30.offset == 0 && s30.velocity == 0);
    v30 = 42;
    assert(!am_inertial_advance(&s30, 3, -1, .1f, &v30) && v30 == 42);
    {
        AMInertialQuat partial = {{9, 9, 9}, 9, 9, 0};
        float invalid_velocity[3] = {NAN, 0, 0};
        assert(!am_inertial_quat_start(&partial, q_src, q_dst, invalid_velocity));
        assert(partial.angle != 9 && partial.angular_velocity == 9 && !partial.active);
    }
}

static void two_bone_ik_math(void)
{
    float root_l[3] = {-0.12f, 0.90f, 0.0f};
    float target_l[3] = {-0.12f, 0.15f, 0.25f};
    float pole_l[3] = {-0.12f, 0.55f, 1.0f};
    float root_r[3] = {0.12f, 0.90f, 0.0f};
    float target_r[3] = {0.12f, 0.15f, 0.25f};
    float pole_r[3] = {0.12f, 0.55f, 1.0f};
    float far_target[3] = {-0.12f, -2.0f, 0.0f};
    float mid_l[3], end_l[3], mid_r[3], end_r[3];
    double d_upper, d_lower, reach;

    assert(am_solve_two_bone_ik(root_l, target_l, pole_l, 0.44f, 0.42f, 0.995f, mid_l, end_l));
    d_upper = sqrt((mid_l[0]-root_l[0])*(mid_l[0]-root_l[0]) +
                   (mid_l[1]-root_l[1])*(mid_l[1]-root_l[1]) +
                   (mid_l[2]-root_l[2])*(mid_l[2]-root_l[2]));
    d_lower = sqrt((end_l[0]-mid_l[0])*(end_l[0]-mid_l[0]) +
                   (end_l[1]-mid_l[1])*(end_l[1]-mid_l[1]) +
                   (end_l[2]-mid_l[2])*(end_l[2]-mid_l[2]));
    assert(fabs(d_upper - 0.44) < 1e-4 && fabs(d_lower - 0.42) < 1e-4);
    assert(mid_l[2] > root_l[2]); /* bends toward forward pole */

    /* Mirrored symmetry across X */
    assert(am_solve_two_bone_ik(root_r, target_r, pole_r, 0.44f, 0.42f, 0.995f, mid_r, end_r));
    assert(near(mid_l[0], -mid_r[0]) && near(mid_l[1], mid_r[1]) && near(mid_l[2], mid_r[2]));
    assert(near(end_l[0], -end_r[0]) && near(end_l[1], end_r[1]) && near(end_l[2], end_r[2]));

    /* Reach clamp prevents overextension */
    assert(am_solve_two_bone_ik(root_l, far_target, pole_l, 0.44f, 0.42f, 0.98f, mid_l, end_l));
    reach = sqrt((end_l[0]-root_l[0])*(end_l[0]-root_l[0]) +
                 (end_l[1]-root_l[1])*(end_l[1]-root_l[1]) +
                 (end_l[2]-root_l[2])*(end_l[2]-root_l[2]));
    assert(reach <= (0.44 + 0.42) * 0.98 + 1e-4);

    /* Invalid / degenerate inputs rejected */
    assert(!am_solve_two_bone_ik(root_l, target_l, pole_l, 0.0f, 0.42f, 0.99f, mid_l, end_l));
    assert(!am_solve_two_bone_ik(root_l, target_l, pole_l, 0.44f, 0.42f, 1.2f, mid_l, end_l));
    far_target[0] = NAN;
    assert(!am_solve_two_bone_ik(root_l, far_target, pole_l, 0.44f, 0.42f, 0.99f, mid_l, end_l));
}

static void paired_interaction_and_lod(void)
{
    AMPairedContact pair = {1, 1, {10.0f, 0.0f, 20.0f}, 0.0f, 1.0f, 0.35f, 0.80f};
    float offset[3] = {0.0f, 0.0f, -0.55f}, pos[3] = {0}, yaw = 0.0f, phase = 0.0f;
    int in_contact = -1;
    AMLodConfig cfg;
    AMLodTier t;

    assert(am_paired_sync_eval(&pair, 1.40f, &phase, &in_contact));
    assert(near(phase, 0.50f) && in_contact == 1);
    assert(am_paired_participant_pose(&pair, offset, 3.1415926f, pos, &yaw));
    assert(near(pos[0], 10.0f) && near(pos[2], 19.45f) && near(yaw, 3.1415926f));

    pair.partner_ready = 0;
    phase = 7; in_contact = 7;
    assert(!am_paired_sync_eval(&pair, 1.40f, &phase, &in_contact) && phase == 0 && in_contact == 0);
    phase = 7; in_contact = 7;
    assert(!am_paired_sync_eval(NULL, 1.40f, &phase, &in_contact) && phase == 7 && in_contact == 7);
    pos[0] = pos[1] = pos[2] = yaw = 7;
    assert(!am_paired_participant_pose(&pair, offset, 0, pos, &yaw));
    assert(pos[0] == 7 && pos[1] == 7 && pos[2] == 7 && yaw == 7);

    am_lod_config_default(NULL);
    assert(am_lod_select(NULL, AM_LOD_REDUCED, 10, 1, 0) == AM_LOD_FULL);
    assert(am_lod_select(NULL, AM_LOD_FULL, NAN, 1, 0) == AM_LOD_CULLED);
    am_lod_config_default(&cfg);
    t = am_lod_select(&cfg, AM_LOD_FULL, 24.0f, 1, 2);
    assert(t == AM_LOD_FULL); /* hysteresis keeps FULL until 26m */
    t = am_lod_select(&cfg, AM_LOD_REDUCED, 24.0f, 1, 2);
    assert(t == AM_LOD_REDUCED); /* hysteresis holds REDUCED until <= 22m */
    assert(am_lod_select(&cfg, AM_LOD_FULL, 10.0f, 0, 0) == AM_LOD_CULLED);
    assert(am_lod_select(&cfg, AM_LOD_FULL, 10.0f, 1, cfg.max_full_rigs) == AM_LOD_REDUCED);
    assert(am_lod_needs_reentry_blend(AM_LOD_CULLED, AM_LOD_FULL) == 1);
    assert(am_lod_needs_reentry_blend(AM_LOD_REDUCED, AM_LOD_FULL) == 0);
}

static void clip_trajectory_extraction(void)
{
    /* 1) In-place clip (< 0.05m planar displacement): never fabricates trajectory. */
    float ip_x[4] = {0.0f, 0.01f, -0.01f, 0.0f};
    float ip_z[4] = {0.0f, 0.02f, 0.01f, 0.0f};
    float traj[15], full[AM_DIMENSIONS];
    float foot[8] = {0.1f, 0.2f, -0.1f, -0.2f, 0.0f, 1.0f, 0.0f, -1.0f};
    int authored = -1, i;

    assert(am_extract_root_trajectory(traj, ip_x, ip_z, NULL, 4, 1, 30.0f, 1, &authored));
    assert(authored == 0);
    for (i = 0; i < 9; ++i) assert(near(traj[i], 0.0f));
    for (i = 0; i < 3; ++i) assert(near(traj[9 + i * 2], 0.0f) && near(traj[10 + i * 2], 1.0f));

    /* 2) Authored-planar loop moving at 4.0 m/s along +X (yaw = pi/2 -> facing +X). */
    float ap_x[31], ap_z[31], ap_yaw[31];
    for (i = 0; i <= 30; ++i) {
        ap_x[i] = 4.0f * ((float)i / 30.0f);
        ap_z[i] = 0.0f;
        ap_yaw[i] = 1.57079632679f; /* +X world = local +Z */
    }
    assert(am_build_clip_features(full, foot, ap_x, ap_z, ap_yaw, 31, 10, 30.0f, 1, 0.45f, &authored));
    assert(authored == 1);
    assert(near(full[8], 0.0f) && near(full[9], 4.0f) && near(full[10], 0.0f));
    assert(near(full[11], 0.0f) && near(full[12], 0.8f));  /* 0.2s * 4 m/s */
    assert(near(full[13], 0.0f) && near(full[14], 1.6f));  /* 0.4s * 4 m/s */
    assert(near(full[15], 0.0f) && near(full[16], 2.4f));  /* 0.6s * 4 m/s */
    assert(near(full[17], 0.0f) && near(full[18], 1.0f));
    assert(near(full[23], 0.45f));

    /* 3) Non-finite / invalid inputs fail closed without mutating output. */
    ap_x[5] = NAN;
    assert(!am_extract_root_trajectory(traj, ap_x, ap_z, ap_yaw, 31, 0, 30.0f, 1, &authored));
    assert(!am_extract_root_trajectory(traj, ip_x, ip_z, NULL, 1, 0, 30.0f, 0, &authored));
    assert(!am_extract_root_trajectory(traj, ip_x, ip_z, NULL, 4, 0, 0.0f, 0, &authored));
    assert(!am_build_clip_features(full, foot, ip_x, ip_z, NULL, 4, 0, 30.0f, 0, -0.1f, &authored));

    /* Large but finite sampling rates can lose cycle remainder precision.
     * Fail safely, without touching outputs, rather than indexing outside x/z. */
    {
        float x[4] = {0, 1, 2, 3}, z[4] = {0, 0, 0, 0};
        int failures = 0;
        for (i = 1; i < 128; ++i) {
            int j, ok;
            float fps = ldexpf(1.234567f, i);
            for (j = 0; j < 15; ++j) traj[j] = 17;
            authored = 23;
            ok = am_extract_root_trajectory(traj, x, z, NULL, 4, 0, fps, 1, &authored);
            if (!ok) {
                ++failures;
                assert(authored == 23);
                for (j = 0; j < 15; ++j) assert(traj[j] == 17);
            }
        }
        assert(failures > 0);
    }
}

/* Event-synced release selection (#692): viability bounds, cost order, fallback. */
static void contact_deadline_selection(void)
{
    AMRow r = {0}; AMQuery q; AMContactMatch m;
    am_init(&db);
    r.time = .125f; r.feature[23] = .30f;
    assert(am_add(&db, &r));
    r.clip = 1; r.time = .625f; r.feature[9] = 3; r.feature[23] = .45f;
    assert(am_add(&db, &r));
    assert(am_finalize(&db));
    am_query_init(&q); q.feature[9] = 2.8f; q.feature[23] = .45f;
    m.row = 77;
    /* both rows viable: the lowest-cost row wins with its required rate */
    assert(am_search_contact_deadline(&db, &q, .5f, .5f, 1.8f, &m));
    assert(m.row == 1 && near(m.entry_s, .625f) && near(m.contact_s, 1.075f) && near(m.rate, .9f));
    /* cheapest row falls outside the rate scale: the viable fallback wins */
    assert(am_search_contact_deadline(&db, &q, .22f, .5f, 1.8f, &m));
    assert(m.row == 0 && near(m.entry_s, .125f) && near(m.contact_s, .425f) && near(m.rate, .30f / .22f));
    /* no row meets the deadline: clean miss state for am_search fallback */
    assert(am_search_contact_deadline(&db, &q, 1.2f, .5f, 1.8f, &m));
    assert(m.row == -1 && m.entry_s == 0 && m.contact_s == 0 && m.rate == 0);
    q.clip = 0;
    assert(am_search_contact_deadline(&db, &q, .5f, .5f, 1.8f, &m) && m.row == 0);
    q.clip = AM_ANY; q.action = 5;
    assert(am_search_contact_deadline(&db, &q, .5f, .5f, 1.8f, &m) && m.row == -1);
    q.action = AM_ANY;
    /* rows declaring no contact are never viable, even at zero cost and even
     * when their would-be rate lies inside the bounds */
    r.clip = 2; r.feature[23] = AM_NO_CONTACT;
    assert(am_add(&db, &r));
    r.clip = 3;
    assert(am_add(&db, &r)); /* identical tie partner for the sentinel row */
    assert(am_finalize(&db));
    q.feature[9] = 3; q.feature[23] = AM_NO_CONTACT;
    assert(am_search_contact_deadline(&db, &q, .875f, .5f, 1.8f, &m) && m.row == 1);
    assert(am_search_contact_deadline(&db, &q, 1.5f, .5f, 1.8f, &m) && m.row == -1);
    /* ties resolve in insertion order (rows 1, 4, 5 share identical features) */
    r.feature[23] = .45f;
    r.clip = 4;
    assert(am_add(&db, &r));
    r.clip = 5;
    assert(am_add(&db, &r));
    assert(am_finalize(&db));
    q.feature[23] = .45f;
    assert(am_search_contact_deadline(&db, &q, .5f, .5f, 1.8f, &m) && m.row == 1);
    /* invalid input returns 0 and leaves the match unchanged */
    m.row = 77;
    assert(!am_search_contact_deadline(NULL, &q, .5f, .5f, 1.8f, &m) && m.row == 77);
    assert(!am_search_contact_deadline(&db, NULL, .5f, .5f, 1.8f, &m) && m.row == 77);
    assert(!am_search_contact_deadline(&db, &q, .5f, .5f, 1.8f, NULL));
    assert(!am_search_contact_deadline(&db, &q, 0, .5f, 1.8f, &m) && m.row == 77);
    assert(!am_search_contact_deadline(&db, &q, NAN, .5f, 1.8f, &m) && m.row == 77);
    assert(!am_search_contact_deadline(&db, &q, .5f, 0, 1.8f, &m) && m.row == 77);
    assert(!am_search_contact_deadline(&db, &q, .5f, 2, 1, &m) && m.row == 77);
    r.clip = 9;
    assert(am_add(&db, &r)); /* mutation invalidates readiness */
    assert(!am_search_contact_deadline(&db, &q, .5f, .5f, 1.8f, &m) && m.row == 77);
    assert(am_finalize(&db));
    /* robust fallback: an all-zero (missing/zero trajectory) query still selects */
    {
        float foot[8] = {0};
        assert(am_build_features(q.feature, foot, 0, 0, 0, 0, 0, 0, .30f));
        assert(am_search_contact_deadline(&db, &q, .5f, .5f, 1.8f, &m) && m.row >= 0);
    }
}

/* ---- rig helpers (#830) ---- */
static const char *RIG_NAMES[] = { "hips", "chest", "R_arm", "R_fore", "R_hand", "R_thigh", "R_shin", "R_foot",
    "R_clav", "R_elbow", "R_knee", "R_fore_tw", "R_toe", "R_f1_0", "R_f1_1", "R_f1_2" };
static const char *rig_name(const void *ctx, int i) { (void)ctx; return RIG_NAMES[i]; }
static void rig_turn(float *b, float x, float y, float z, float rad)
{
    b[3] = x*sinf(rad/2); b[4] = y*sinf(rad/2); b[5] = z*sinf(rad/2); b[6] = cosf(rad/2);
}
static float rig_angle(const float *b) { float w = fabsf(b[6]); return 2.0f*acosf(w > 1.0f ? 1.0f : w); }
static void rig_helpers(void)
{
    enum { N = 16, S = 10 };
    static const float at[N][3] = { {0,.95f,0}, {0,1.25f,0}, {-.2f,1.4f,0}, {-.2f,1.1f,0}, {-.2f,.85f,0}, {-.1f,.92f,0}, {-.1f,.5f,0},
        {-.1f,.08f,0}, {-.04f,1.4f,0}, {-.2f,1.1f,0}, {-.1f,.5f,0}, {-.2f,.95f,0}, {-.1f,.03f,.13f}, {-.2f,.77f,0}, {-.2f,.73f,0}, {-.2f,.70f,0} };
    float bind[N*S], pose[N*S], tip0;
    AMRig rig;
    AMRigDrive d;
    int i, k;
    memset(bind, 0, sizeof(bind));
    for (i = 0; i < N; i++) { for (k = 0; k < 3; k++) bind[i*S + k] = at[i][k]; bind[i*S + 6] = 1.0f; }
    assert(am_rig_init(NULL, N, bind, S, rig_name, NULL) == -1);
    assert(am_rig_init(&rig, AM_RIG_MAX_BONES + 1, bind, S, rig_name, NULL) == -1);
    assert(am_rig_init(&rig, 8, bind, S, rig_name, NULL) == 0);          /* a plain rig is fine: nothing to drive */
    assert(am_rig_init(&rig, N, bind, S, rig_name, NULL) == 8);
    am_rig_drive_default(&d);
    for (i = 0; i < 2; i++) for (k = 0; k < 5; k++) d.curl[i][k] = 0;
    /* bind pose in, bind pose out */
    memcpy(pose, bind, sizeof(pose));
    for (i = 8; i < N; i++) memset(&pose[i*S], 0, 7*sizeof(float));
    am_rig_apply(&rig, pose, S, &d);
    for (i = 0; i < N*S; i++) assert(fabsf(pose[i] - bind[i]) < 1e-4f);
    /* a bent knee: the volume bone sits on the joint at half the bend */
    rig_turn(&pose[6*S], 1, 0, 0, 1.2f);
    am_rig_apply(&rig, pose, S, &d);
    assert(fabsf(rig_angle(&pose[10*S]) - 0.6f) < 1e-3f && fabsf(pose[10*S + 1] - .5f) < 1e-5f);
    /* a turned wrist: the forearm takes 60% of the twist and none of a plain bend */
    rig_turn(&pose[4*S], 0, 1, 0, 1.0f);
    am_rig_apply(&rig, pose, S, &d);
    assert(rig_angle(&pose[11*S]) > 0.5f && rig_angle(&pose[11*S]) < 0.7f);
    rig_turn(&pose[4*S], 1, 0, 0, 1.0f);
    am_rig_apply(&rig, pose, S, &d);
    assert(rig_angle(&pose[11*S]) < 1e-3f);
    /* heel lift: the toe stays flat near the turf and goes along with the foot in the air */
    rig_turn(&pose[7*S], 1, 0, 0, 0.6f);
    am_rig_apply(&rig, pose, S, &d);
    assert(rig_angle(&pose[12*S]) < 0.05f);
    pose[7*S + 1] = 0.6f;
    am_rig_apply(&rig, pose, S, &d);
    assert(fabsf(rig_angle(&pose[12*S]) - 0.6f) < 1e-3f);
    /* fingers close in proportion and only that hand's */
    rig_turn(&pose[4*S], 1, 0, 0, 0);
    tip0 = pose[15*S + 1];
    d.curl[0][1] = 1; am_rig_apply(&rig, pose, S, &d); tip0 = pose[15*S + 1];
    d.curl[1][1] = 1; am_rig_apply(&rig, pose, S, &d);
    assert(pose[15*S + 1] > tip0 + 0.03f);
    for (i = 0; i < N; i++) for (k = 0; k < 7; k++) assert(pose[i*S + k] == pose[i*S + k]);
}

int main(void) { action_step_events(); features(); matching(); database_contract(); timing(); smoothing(); gait_direction(); loop_advance(); correction_ramp(); arm_profile(); still_rotation(); contact_drift(); direction_angle(); mirrored_rotation(); local_rotation(); rotation_distance(); rigid_rebase(); guarded_fade(); gait_counter_twist(); manifest_contact_metadata_ingestion(); database_stats_and_versioning(); inertialisation_transitions(); two_bone_ik_math(); paired_interaction_and_lod(); clip_trajectory_extraction(); contact_deadline_selection(); rig_helpers(); puts("arena motion tests passed"); return 0; }
