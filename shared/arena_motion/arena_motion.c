#include "arena_motion.h"
#include "../sports_core/portable_math.h"
#include <float.h>
#include <math.h>
#include <string.h>


void am_init(AMDatabase *db)
{
    int i;
    if (!db) return;
    memset(db, 0, sizeof(*db));
    for (i = 0; i < AM_DIMENSIONS; ++i) db->weight[i] = 1.0f;
    for (i = 4; i < 8; ++i) db->weight[i] = 1.3f;
    db->weight[8] = db->weight[9] = .8f; db->weight[10] = .7f;
    for (i = 11; i < 17; ++i) db->weight[i] = 1.5f;
    for (i = 17; i < 23; ++i) db->weight[i] = 1.2f;
    db->weight[23] = 12.0f;
}

int am_add(AMDatabase *db, const AMRow *row)
{
    int i;
    if (!db || !row || db->count < 0 || db->count >= AM_MAX_ROWS || row->clip < 0 || row->category < 0 ||
        row->ball < 0 || row->action < 0 || !isfinite(row->time) || row->time < 0) return 0;
    for (i = 0; i < AM_DIMENSIONS; ++i) if (!isfinite(row->feature[i])) return 0;
    db->rows[db->count++] = *row; db->ready = 0;
    return 1;
}

int am_finalize(AMDatabase *db)
{
    int i, j;
    if (!db || db->count <= 0 || db->count > AM_MAX_ROWS) return 0;
    db->ready = 0;
    for (j = 0; j < AM_DIMENSIONS; ++j) {
        double mean = 0, variance = 0, floor = j < 4 ? .05 : .2;
        if (!isfinite(db->weight[j]) || db->weight[j] < 0) return 0;
        for (i = 0; i < db->count; ++i) mean += db->rows[i].feature[j];
        mean /= db->count;
        for (i = 0; i < db->count; ++i) {
            double d = db->rows[i].feature[j] - mean; variance += d*d;
        }
        db->scale[j] = (float)fmax(sqrt(variance / db->count), floor);
        if (!isfinite(db->scale[j])) return 0;
    }
    db->ready = 1; return 1;
}

void am_query_init(AMQuery *query)
{
    if (!query) return;
    memset(query, 0, sizeof(*query));
    query->clip = query->category = query->ball = query->action = AM_ANY;
}

int am_search_if(const AMDatabase *db, const AMQuery *q, AMRowPredicate predicate, void *context)
{
    int i, j, best = -1; double best_cost = DBL_MAX;
    if (!db || !q || !db->ready || db->count <= 0 || db->count > AM_MAX_ROWS) return -1;
    for (j = 0; j < AM_DIMENSIONS; ++j)
        if (!isfinite(q->feature[j]) || !isfinite(db->scale[j]) || db->scale[j] <= 0 ||
            !isfinite(db->weight[j]) || db->weight[j] < 0) return -1;
    for (i = 0; i < db->count; ++i) {
        const AMRow *r = &db->rows[i]; double cost = 0;
        if ((q->clip != AM_ANY && q->clip != r->clip) ||
            (q->category != AM_ANY && q->category != r->category) ||
            (q->ball != AM_ANY && q->ball != r->ball) ||
            (q->action != AM_ANY && q->action != r->action) ||
            (predicate && !predicate(r, context))) continue;
        for (j = 0; j < AM_DIMENSIONS; ++j) {
            double d = ((double)q->feature[j] - r->feature[j]) / db->scale[j];
            cost += db->weight[j] * d * d;
        }
        if (cost < best_cost) { best_cost = cost; best = i; }
    }
    return best;
}

int am_search(const AMDatabase *db, const AMQuery *q)
{
    return am_search_if(db, q, NULL, NULL);
}

int am_search_contact_deadline(const AMDatabase *db, const AMQuery *q,
                               float deadline_s, float rate_min, float rate_max,
                               AMContactMatch *match)
{
    int i, j, best = -1;
    double best_cost = DBL_MAX, best_ttc = 0.0;
    if (!db || !q || !match || !db->ready || db->count <= 0 || db->count > AM_MAX_ROWS) return 0;
    if (!isfinite(deadline_s) || deadline_s <= 0 ||
        !isfinite(rate_min) || !isfinite(rate_max) || rate_min <= 0 || rate_min > rate_max) return 0;
    for (j = 0; j < AM_DIMENSIONS; ++j)
        if (!isfinite(q->feature[j]) || !isfinite(db->scale[j]) || db->scale[j] <= 0 ||
            !isfinite(db->weight[j]) || db->weight[j] < 0) return 0;
    for (i = 0; i < db->count; ++i) {
        const AMRow *r = &db->rows[i];
        double cost = 0, ttc, rate;
        if ((q->clip != AM_ANY && q->clip != r->clip) ||
            (q->category != AM_ANY && q->category != r->category) ||
            (q->ball != AM_ANY && q->ball != r->ball) ||
            (q->action != AM_ANY && q->action != r->action)) continue;
        ttc = r->feature[23];
        if (!(ttc >= 0.0) || ttc >= (double)AM_NO_CONTACT) continue;
        rate = ttc / (double)deadline_s;
        if (rate < (double)rate_min || rate > (double)rate_max) continue;
        for (j = 0; j < AM_DIMENSIONS; ++j) {
            double d = ((double)q->feature[j] - r->feature[j]) / db->scale[j];
            cost += db->weight[j] * d * d;
        }
        if (cost < best_cost) { best_cost = cost; best = i; best_ttc = ttc; }
    }
    if (best < 0) {
        match->row = -1;
        match->entry_s = match->contact_s = match->rate = 0.0f;
    } else {
        match->row = best;
        match->entry_s = db->rows[best].time;
        match->contact_s = (float)((double)db->rows[best].time + best_ttc);
        match->rate = (float)(best_ttc / (double)deadline_s);
    }
    return 1;
}

int am_build_features(float out[AM_DIMENSIONS], const float foot[8],
                      float vx, float vz, float yaw_rate,
                      float desired_vx, float desired_vz, float desired_yaw_rate,
                      float time_to_contact)
{
    const float times[3] = {.2f, .4f, .6f}; int i;
    float values[7] = {vx, vz, yaw_rate, desired_vx, desired_vz, desired_yaw_rate, time_to_contact};
    if (!out || !foot) return 0;
    for (i = 0; i < 8; ++i) if (!isfinite(foot[i])) return 0;
    for (i = 0; i < 7; ++i) if (!isfinite(values[i])) return 0;
    if (time_to_contact < 0) return 0;
    memcpy(out, foot, 8 * sizeof(float)); out[8] = vx; out[9] = vz; out[10] = yaw_rate;
    for (i = 0; i < 3; ++i) {
        float t = times[i], gain = (float)(1.0 - am_expf(-4.0f * t)) * .25f;
        float yaw = desired_yaw_rate * t;
        out[11 + i*2] = desired_vx*t + (vx-desired_vx)*gain;
        out[12 + i*2] = desired_vz*t + (vz-desired_vz)*gain;
        out[17 + i*2] = am_sinf(yaw); out[18 + i*2] = am_cosf(yaw);
    }
    out[23] = fminf(time_to_contact, AM_NO_CONTACT);
    for (i = 0; i < AM_DIMENSIONS; ++i) if (!isfinite(out[i])) return 0;
    return 1;
}

int am_action_time(float elapsed, float deadline, float entry, float contact,
                   float rate_after, float clip_end, float *clip_time)
{
    double t;
    if (!clip_time || !isfinite(elapsed) || !isfinite(deadline) || !isfinite(entry) ||
        !isfinite(contact) || !isfinite(rate_after) || !isfinite(clip_end) ||
        elapsed < 0 || deadline <= 0 || entry < 0 || contact < entry ||
        clip_end < contact || rate_after < 0) return 0;
    t = elapsed < deadline ? (double)entry + ((double)contact-entry) * ((double)elapsed/deadline)
                           : (double)contact + ((double)elapsed-deadline)*rate_after;
    *clip_time = (float)fmin(t, clip_end);
    return isfinite(*clip_time);
}

float am_smooth(float current, float target, float dt, float response)
{
    double result, blend;
    if (!isfinite(current) || !isfinite(target) || !isfinite(dt) || !isfinite(response) || dt < 0 || response <= 0) return current;
    blend = -expm1(-(double)dt / response);
    result = (double)current + ((double)target - current) * blend;
    return (float)result;
}

int am_gait_reverse(const float *left, const float *right, int frames)
{
    float low[2] = {FLT_MAX, FLT_MAX}; double sum = 0; int count = 0;
    const float *feet[2] = {left, right};
    if (!left || !right || frames < 8 || frames > 1000000) return -1;
    for (int s = 0; s < 2; ++s) for (int i = 0; i < frames; ++i) {
        float y = feet[s][2*i], z = feet[s][2*i+1];
        if (!isfinite(y) || !isfinite(z)) return -1;
        if (y < low[s]) low[s] = y;
    }
    for (int s = 0; s < 2; ++s) for (int i = 0; i < frames; ++i) {
        int j = (i+1) % frames;
        float y0 = feet[s][2*i], y1 = feet[s][2*j];
        if (y0 <= low[s]+.06f && y1 <= low[s]+.06f) {
            sum += (double)feet[s][2*j+1] - feet[s][2*i+1];
            count++;
        }
    }
    if (count < 6 || fabs(sum / count) < .005) return -1;
    return sum > 0 ? 1 : 0;
}

float am_loop_advance(float time, float dt, float rate, float length)
{
    double t;
    if (!isfinite(time) || !isfinite(dt) || !isfinite(rate) || !isfinite(length) ||
        dt < 0 || rate < 0 || length <= 0) return time;
    t = fmod((double)time + (double)dt * rate, (double)length);
    if (t < 0) t += length;
    return (float)t;
}

float am_smoothstep(float x)
{
    if (!isfinite(x) || x <= 0.0f) return 0.0f;
    if (x >= 1.0f) return 1.0f;
    return x*x*(3.0f - 2.0f*x);
}

float am_arm_swing_profile(const float *arm, const float *leg, int n, float *centre, float *radius)
{
    double ma = 0, ml = 0, aa = 0, ll = 0, al = 0;
    float amin = FLT_MAX, amax = -FLT_MAX, lmin = FLT_MAX, lmax = -FLT_MAX;
    if (!arm || !leg || !centre || !radius || n < 8 || n > 1000000) return 0;
    for (int i = 0; i < n; ++i) {
        if (!isfinite(arm[i]) || !isfinite(leg[i])) return 0;
        if (arm[i] < amin) amin = arm[i];
        if (arm[i] > amax) amax = arm[i];
        if (leg[i] < lmin) lmin = leg[i];
        if (leg[i] > lmax) lmax = leg[i];
        ma += arm[i]; ml += leg[i];
    }
    ma /= n; ml /= n;
    for (int i = 0; i < n; ++i) {
        double a = arm[i]-ma, l = leg[i]-ml;
        aa += a*a; ll += l*l; al += a*l;
    }
    if (amax-amin < .06f || lmax-lmin < .12f || aa < 1e-8 || ll < 1e-8 || al/sqrt(aa*ll) < .5) return 0;
    *centre = (float)ml; *radius = fmaxf((lmax-lmin)*.5f, .06f);
    return am_smoothstep((.23f - (amax-amin))/.12f);
}

float am_rotation_stillness(const float *samples, int n)
{
    double reference[4], norm = 0, largest = 0;
    if (!samples || n < 8 || n > 1000000) return 0;
    for (int k = 0; k < 4; ++k) { if (!isfinite(samples[k])) return 0; norm += (double)samples[k]*samples[k]; }
    if (norm < 1e-12) return 0;
    norm = sqrt(norm); for (int k = 0; k < 4; ++k) reference[k] = samples[k]/norm;
    for (int i = 0; i < n; ++i) {
        double d = 0, len = 0;
        for (int k = 0; k < 4; ++k) {
            double v = samples[4*i+k]; if (!isfinite(v)) return 0;
            len += v*v; d += reference[k]*v;
        }
        if (len < 1e-12) return 0;
        d = fmin(1.0, fabs(d/sqrt(len)));
        { double angle = 2*acos(d); if (angle > largest) largest = angle; }
    }
    return am_smoothstep((float)((.08-largest)/.04));
}
float am_bounded_rotation_weight(float angle, float limit, float blend)
{
    if (!isfinite(angle) || !isfinite(limit) || !isfinite(blend) || angle <= 0 || limit <= 0 || blend <= 0) return 0;
    if (blend > 1) blend = 1;
    return blend * fminf(1, limit/angle);
}

void am_contact_drift_reset(AMContactDrift *drift)
{
    if (drift) { drift->distance = 0; drift->seconds = 0; drift->intervals = 0;
        drift->previous_x = drift->previous_z = 0; drift->previous_contact = 0; }
}

void am_contact_drift_sample(AMContactDrift *drift, float x, float z, float dt, int contact)
{
    if (!drift) return;
    if (!isfinite(x) || !isfinite(z) || !isfinite(dt) || dt <= 0) {
        drift->previous_contact = 0; return;
    }
    if (contact && drift->previous_contact) {
        double dx = (double)x - drift->previous_x, dz = (double)z - drift->previous_z;
        drift->distance += hypot(dx, dz); drift->seconds += dt; ++drift->intervals;
    }
    drift->previous_x = x; drift->previous_z = z; drift->previous_contact = !!contact;
}

int am_direction_angle(const float a[3], const float b[3], float *out)
{
    double aa = 0, bb = 0, ab = 0;
    if (!a || !b || !out) return 0;
    for (int i = 0; i < 3; ++i) {
        if (!isfinite(a[i]) || !isfinite(b[i])) return 0;
        aa += (double)a[i]*a[i]; bb += (double)b[i]*b[i]; ab += (double)a[i]*b[i];
    }
    if (aa < 1e-16 || bb < 1e-16) return 0;
    *out = (float)acos(fmax(-1.0, fmin(1.0, ab/(sqrt(aa)*sqrt(bb)))));
    return 1;
}

int am_mirror_rotation_x(const float input[4], float out[4])
{
    double norm=0; float q[4];
    if (!input || !out) return 0;
    for (int i=0;i<4;++i) { if (!isfinite(input[i])) return 0; norm+=(double)input[i]*input[i]; }
    if (norm<1e-12) return 0;
    norm=sqrt(norm); q[0]=(float)(input[0]/norm); q[1]=(float)(-input[1]/norm);
    q[2]=(float)(-input[2]/norm); q[3]=(float)(input[3]/norm);
    for (int i=0;i<4;++i) out[i]=q[i];
    return 1;
}

int am_rotation_compose_local(const float rotation[4], const float axis[3], float radians, float out[4])
{
    double n=0, an=0, q[4], v[3], t[4], half;
    if (!rotation || !axis || !out || !isfinite(radians)) return 0;
    for (int i=0;i<4;i++) { if (!isfinite(rotation[i])) return 0; n+=(double)rotation[i]*rotation[i]; }
    for (int i=0;i<3;i++) { if (!isfinite(axis[i])) return 0; an+=(double)axis[i]*axis[i]; }
    if (n<1e-12 || an<1e-12) return 0;
    n=sqrt(n); an=sqrt(an); half=(double)radians*.5;
    for (int i=0;i<4;i++) q[i]=rotation[i]/n;
    for (int i=0;i<3;i++) v[i]=axis[i]/an*sin(half);
    t[0]=q[3]*v[0]+q[0]*cos(half)+q[1]*v[2]-q[2]*v[1];
    t[1]=q[3]*v[1]-q[0]*v[2]+q[1]*cos(half)+q[2]*v[0];
    t[2]=q[3]*v[2]+q[0]*v[1]-q[1]*v[0]+q[2]*cos(half);
    t[3]=q[3]*cos(half)-q[0]*v[0]-q[1]*v[1]-q[2]*v[2];
    for (int i=0;i<4;i++) out[i]=(float)t[i];
    return 1;
}

int am_rotation_distance(const float a[4], const float b[4], float *out)
{
    double aa=0,bb=0,dot=0;
    if (!a || !b || !out) return 0;
    for (int i=0;i<4;i++) {
        if (!isfinite(a[i]) || !isfinite(b[i])) return 0;
        aa+=(double)a[i]*a[i]; bb+=(double)b[i]*b[i]; dot+=(double)a[i]*b[i];
    }
    if (aa<1e-12 || bb<1e-12) return 0;
    *out=(float)(2*acos(fmin(1.0,fabs(dot/(sqrt(aa)*sqrt(bb))))));
    return 1;
}

int am_viable_playback_rate(const AMAuthoredWindow *win, float row_time, float remaining_s, float *out_rate)
{
    float windup, speed;
    if (!win || !out_rate || !isfinite(row_time) || !isfinite(remaining_s) ||
        !isfinite(win->start_s) || !isfinite(win->contact_s) || !isfinite(win->end_s) || !isfinite(win->authored_rate) ||
        remaining_s < 0.13f || win->contact_s <= win->start_s || win->end_s < win->contact_s || win->authored_rate <= 0.0f ||
        row_time < win->start_s || row_time >= win->contact_s) return 0;
    windup = win->contact_s - row_time;
    if (windup < 0.015f || !isfinite(windup)) return 0;
    speed = windup / remaining_s;
    if (!isfinite(speed) || speed < win->authored_rate * 0.5f || speed > win->authored_rate * 1.8f) return 0;
    *out_rate = speed;
    return 1;
}

float am_guarded_fade(float current, int permitted, float dt, float attack_seconds)
{
    double value;
    if (!permitted || !isfinite(current) || !isfinite(dt) || !isfinite(attack_seconds) || dt<0 || attack_seconds<=0) return 0;
    value=fmax(0.0,fmin(1.0,(double)current))+(double)dt/attack_seconds;
    return (float)fmin(1.0,value);
}

static void am_quat_multiply(const double a[4], const double b[4], double out[4])
{
    out[0]=a[3]*b[0]+a[0]*b[3]+a[1]*b[2]-a[2]*b[1];
    out[1]=a[3]*b[1]-a[0]*b[2]+a[1]*b[3]+a[2]*b[0];
    out[2]=a[3]*b[2]+a[0]*b[1]-a[1]*b[0]+a[2]*b[3];
    out[3]=a[3]*b[3]-a[0]*b[0]-a[1]*b[1]-a[2]*b[2];
}

int am_rebase_rigid_pose(const float old_pos[3], const float old_rot[4],
                         const float new_pos[3], const float new_rot[4],
                         const float child_pos[3], const float child_rot[4],
                         float out_pos[3], float out_rot[4])
{
    double q[3][4], n[3]={0}, inverse[4], delta[4], v[4], t[4], rotated[4], result[4], p[3];
    const float *r[3]={old_rot,new_rot,child_rot};
    if (!old_pos || !old_rot || !new_pos || !new_rot || !child_pos || !child_rot || !out_pos || !out_rot) return 0;
    for (int j=0;j<3;++j) {
        if (!isfinite(old_pos[j]) || !isfinite(new_pos[j]) || !isfinite(child_pos[j])) return 0;
        for (int i=0;i<4;++i) { if (!isfinite(r[j][i])) return 0; n[j]+=(double)r[j][i]*r[j][i]; }
        if (n[j]<1e-12) return 0;
        n[j]=sqrt(n[j]); for (int i=0;i<4;++i) q[j][i]=r[j][i]/n[j];
    }
    for (int i=0;i<3;++i) inverse[i]=-q[0][i];
    inverse[3]=q[0][3];
    am_quat_multiply(q[1],inverse,delta);
    for (int i=0;i<3;++i) { v[i]=(double)child_pos[i]-old_pos[i]; inverse[i]=-delta[i]; }
    v[3]=0; inverse[3]=delta[3];
    am_quat_multiply(delta,v,t); am_quat_multiply(t,inverse,rotated);
    am_quat_multiply(delta,q[2],result);
    for (int i=0;i<3;++i) { p[i]=new_pos[i]+rotated[i]; if (!isfinite(p[i]) || fabs(p[i])>FLT_MAX) return 0; }
    for (int i=0;i<3;++i) out_pos[i]=(float)p[i];
    for (int i=0;i<4;++i) out_rot[i]=(float)result[i];
    return 1;
}

int am_action_step_events(float before, float after, float event, float end, int *events)
{
    int result = 0;
    if (!events || !isfinite(before) || !isfinite(after) || !isfinite(event) || !isfinite(end) ||
        before < 0 || after < before || event < 0 || end <= 0 || event > end) return 0;
    if (before < event && after >= event) result |= AM_STEP_EVENT;
    if (before < end && after >= end) result |= AM_STEP_END;
    *events = result;
    return 1;
}

float am_gait_counter_twist(float leg_lead_m, float leg_span_m, float max_radians)
{
    float u, mag;
    if (!isfinite(leg_lead_m) || !isfinite(leg_span_m) || !isfinite(max_radians) ||
        leg_span_m <= 1e-4f || max_radians <= 0.0f) return 0.0f;
    u = leg_lead_m / leg_span_m;
    mag = am_smoothstep(fabsf(u));
    return (u >= 0.0f ? 1.0f : -1.0f) * max_radians * mag;
}

float am_polish_weight_transfer(float ball_hand_bias, float max_shift_m)
{
    if (!isfinite(ball_hand_bias) || !isfinite(max_shift_m) || max_shift_m <= 0.0f) return 0.0f;
    if (ball_hand_bias < -1.0f) ball_hand_bias = -1.0f;
    if (ball_hand_bias > 1.0f) ball_hand_bias = 1.0f;
    return ball_hand_bias * max_shift_m * am_smoothstep(fabsf(ball_hand_bias));
}

float am_polish_look_at_weight(const float viewer_fwd[3], const float to_target[3], float limit_rad, float blend)
{
    float angle, w;
    if (!viewer_fwd || !to_target || !isfinite(limit_rad) || !isfinite(blend) || limit_rad <= 0.0f) return 0.0f;
    if (!am_direction_angle(viewer_fwd, to_target, &angle)) return 0.0f;
    w = am_bounded_rotation_weight(angle, limit_rad, blend);
    return w * am_smoothstep(1.0f - angle / limit_rad);
}

int am_database_stats(const AMDatabase *db, AMDatabaseStats *out)
{
    int j;
    if (!db || !out || db->count < 0 || db->count > AM_MAX_ROWS) return 0;
    memset(out, 0, sizeof(*out));
    out->api_version = AM_API_VERSION;
    out->schema_version = AM_FEATURE_SCHEMA_VERSION;
    out->count = db->count;
    out->ready = db->ready;
    out->memory_bytes = (unsigned long)sizeof(*db);
    if (db->ready && db->count > 0) {
        out->min_scale = FLT_MAX;
        out->max_scale = 0.0f;
        for (j = 0; j < AM_DIMENSIONS; ++j) {
            if (!isfinite(db->scale[j])) return 0;
            if (db->scale[j] < out->min_scale) out->min_scale = db->scale[j];
            if (db->scale[j] > out->max_scale) out->max_scale = db->scale[j];
        }
    }
    return 1;
}

int am_inertial_start(AMInertialState *state, float src_val, float src_vel,
                      float dst_val, float dst_vel)
{
    if (!state || !isfinite(src_val) || !isfinite(src_vel) ||
        !isfinite(dst_val) || !isfinite(dst_vel)) return 0;
    state->offset = src_val - dst_val;
    state->velocity = src_vel - dst_vel;
    state->active = 1;
    return 1;
}

int am_inertial_advance(AMInertialState *state, float dst_val, float dt,
                        float half_life_s, float *out_val)
{
    double y, j1, eydt, next_x, next_v;
    if (!state || !out_val || !isfinite(dst_val) || !isfinite(dt) ||
        !isfinite(half_life_s) || dt < 0.0f || half_life_s <= 1e-5f) return 0;
    if (!state->active || !isfinite(state->offset) || !isfinite(state->velocity)) {
        state->offset = 0.0f;
        state->velocity = 0.0f;
        state->active = 0;
        *out_val = dst_val;
        return 1;
    }
    if (dt == 0.0f) {
        *out_val = dst_val + state->offset;
        return 1;
    }
    /* Critically-damped spring: y = 2 * ln(2) / half_life */
    y = 1.3862943611198906 / (double)half_life_s;
    j1 = (double)state->velocity + (double)state->offset * y;
    eydt = exp(-y * (double)dt);
    next_x = eydt * ((double)state->offset + j1 * (double)dt);
    next_v = eydt * ((double)state->velocity - j1 * y * (double)dt);
    if (fabs(next_x) < 1e-6 && fabs(next_v) < 1e-5) {
        next_x = 0.0;
        next_v = 0.0;
        state->active = 0;
    }
    state->offset = (float)next_x;
    state->velocity = (float)next_v;
    *out_val = dst_val + state->offset;
    return isfinite(*out_val);
}

int am_inertial_quat_start(AMInertialQuat *state, const float src_rot[4],
                           const float dst_rot[4], const float ang_vel[3])
{
    double s[4], d[4], inv_d[4], err[4], ns = 0.0, nd = 0.0, sin_half, angle;
    double ax[3] = {1.0, 0.0, 0.0};
    int i;
    if (!state || !src_rot || !dst_rot) return 0;
    for (i = 0; i < 4; ++i) {
        if (!isfinite(src_rot[i]) || !isfinite(dst_rot[i])) return 0;
        ns += (double)src_rot[i] * src_rot[i];
        nd += (double)dst_rot[i] * dst_rot[i];
    }
    if (ns < 1e-12 || nd < 1e-12) return 0;
    ns = sqrt(ns); nd = sqrt(nd);
    for (i = 0; i < 4; ++i) { s[i] = src_rot[i] / ns; d[i] = dst_rot[i] / nd; }
    inv_d[0] = -d[0]; inv_d[1] = -d[1]; inv_d[2] = -d[2]; inv_d[3] = d[3];
    am_quat_multiply(s, inv_d, err);
    if (err[3] < 0.0) { for (i = 0; i < 4; ++i) err[i] = -err[i]; }
    sin_half = sqrt(err[0]*err[0] + err[1]*err[1] + err[2]*err[2]);
    angle = 2.0 * atan2(sin_half, err[3]);
    if (sin_half > 1e-8) {
        ax[0] = err[0] / sin_half;
        ax[1] = err[1] / sin_half;
        ax[2] = err[2] / sin_half;
    }
    state->axis[0] = (float)ax[0];
    state->axis[1] = (float)ax[1];
    state->axis[2] = (float)ax[2];
    state->angle = (float)angle;
    if (ang_vel) {
        for (i = 0; i < 3; ++i) if (!isfinite(ang_vel[i])) return 0;
        state->angular_velocity = (float)(ang_vel[0]*ax[0] + ang_vel[1]*ax[1] + ang_vel[2]*ax[2]);
    } else {
        state->angular_velocity = 0.0f;
    }
    state->active = 1;
    return 1;
}

int am_inertial_quat_advance(AMInertialQuat *state, const float dst_rot[4],
                             float dt, float half_life_s, float out_rot[4])
{
    double d[4], q_off[4], res[4], nd = 0.0, y, j1, eydt, next_a, next_v, half, sh;
    int i;
    if (!state || !dst_rot || !out_rot || !isfinite(dt) ||
        !isfinite(half_life_s) || dt < 0.0f || half_life_s <= 1e-5f) return 0;
    for (i = 0; i < 4; ++i) {
        if (!isfinite(dst_rot[i])) return 0;
        nd += (double)dst_rot[i] * dst_rot[i];
    }
    if (nd < 1e-12) return 0;
    nd = sqrt(nd);
    for (i = 0; i < 4; ++i) d[i] = dst_rot[i] / nd;

    if (!state->active || !isfinite(state->angle) || !isfinite(state->angular_velocity)) {
        state->angle = 0.0f;
        state->angular_velocity = 0.0f;
        state->active = 0;
        for (i = 0; i < 4; ++i) out_rot[i] = (float)d[i];
        return 1;
    }
    if (dt > 0.0f) {
        y = 1.3862943611198906 / (double)half_life_s;
        j1 = (double)state->angular_velocity + (double)state->angle * y;
        eydt = exp(-y * (double)dt);
        next_a = eydt * ((double)state->angle + j1 * (double)dt);
        next_v = eydt * ((double)state->angular_velocity - j1 * y * (double)dt);
        if (fabs(next_a) < 1e-6 && fabs(next_v) < 1e-5) {
            next_a = 0.0;
            next_v = 0.0;
            state->active = 0;
        }
        state->angle = (float)next_a;
        state->angular_velocity = (float)next_v;
    }
    half = 0.5 * (double)state->angle;
    sh = sin(half);
    q_off[0] = (double)state->axis[0] * sh;
    q_off[1] = (double)state->axis[1] * sh;
    q_off[2] = (double)state->axis[2] * sh;
    q_off[3] = cos(half);
    am_quat_multiply(q_off, d, res);
    nd = sqrt(res[0]*res[0] + res[1]*res[1] + res[2]*res[2] + res[3]*res[3]);
    if (nd < 1e-12) return 0;
    for (i = 0; i < 4; ++i) out_rot[i] = (float)(res[i] / nd);
    return 1;
}

int am_solve_two_bone_ik(const float root[3], const float target[3],
                         const float pole[3], float upper_len, float lower_len,
                         float max_reach_ratio, float out_mid[3], float out_end[3])
{
    double r[3], t[3], pv[3], d[3], dir[3], bend[3];
    double dist, min_r, max_r, u, l, cos_a, sin_a, pdot, bn;
    int i;
    if (!root || !target || !pole || !out_mid || !out_end) return 0;
    if (!isfinite(upper_len) || !isfinite(lower_len) || !isfinite(max_reach_ratio) ||
        upper_len <= 1e-4f || lower_len <= 1e-4f ||
        max_reach_ratio <= 0.0f || max_reach_ratio > 1.0f) return 0;
    for (i = 0; i < 3; ++i) {
        if (!isfinite(root[i]) || !isfinite(target[i]) || !isfinite(pole[i])) return 0;
        r[i] = root[i];
        t[i] = target[i];
        pv[i] = pole[i] - r[i];
        d[i] = t[i] - r[i];
    }
    u = (double)upper_len;
    l = (double)lower_len;
    dist = sqrt(d[0]*d[0] + d[1]*d[1] + d[2]*d[2]);
    max_r = (u + l) * (double)max_reach_ratio;
    min_r = fabs(u - l) + 1e-4;
    if (min_r > max_r) min_r = max_r;
    if (dist < 1e-7) {
        dir[0] = 0.0; dir[1] = -1.0; dir[2] = 0.0;
        dist = min_r;
    } else {
        dir[0] = d[0] / dist; dir[1] = d[1] / dist; dir[2] = d[2] / dist;
        if (dist > max_r) dist = max_r;
        if (dist < min_r) dist = min_r;
    }
    pdot = pv[0]*dir[0] + pv[1]*dir[1] + pv[2]*dir[2];
    for (i = 0; i < 3; ++i) bend[i] = pv[i] - pdot * dir[i];
    bn = sqrt(bend[0]*bend[0] + bend[1]*bend[1] + bend[2]*bend[2]);
    if (bn < 1e-7) {
        /* Fallback orthogonal axis when pole lies on root-target line */
        double alt[3] = {0.0, 0.0, 1.0};
        if (fabs(dir[2]) > 0.9) { alt[0] = 1.0; alt[2] = 0.0; }
        bend[0] = dir[1]*alt[2] - dir[2]*alt[1];
        bend[1] = dir[2]*alt[0] - dir[0]*alt[2];
        bend[2] = dir[0]*alt[1] - dir[1]*alt[0];
        bn = sqrt(bend[0]*bend[0] + bend[1]*bend[1] + bend[2]*bend[2]);
        if (bn < 1e-12) return 0;
    }
    for (i = 0; i < 3; ++i) bend[i] /= bn;
    cos_a = (u*u + dist*dist - l*l) / (2.0 * u * dist);
    if (cos_a > 1.0) cos_a = 1.0;
    if (cos_a < -1.0) cos_a = -1.0;
    sin_a = sqrt(fmax(0.0, 1.0 - cos_a * cos_a));
    for (i = 0; i < 3; ++i) {
        double mid_p = r[i] + (dir[i] * cos_a + bend[i] * sin_a) * u;
        double end_p = r[i] + dir[i] * dist;
        if (!isfinite(mid_p) || !isfinite(end_p)) return 0;
        out_mid[i] = (float)mid_p;
        out_end[i] = (float)end_p;
    }
    return 1;
}

int am_paired_sync_eval(const AMPairedContact *pair, float elapsed_s,
                        float *out_phase, int *out_in_contact)
{
    double rel, phase;
    if (!pair || !out_phase || !out_in_contact) return 0;
    if (!pair->active || !pair->partner_ready ||
        !isfinite(elapsed_s) || !isfinite(pair->start_s) ||
        !isfinite(pair->contact_s) || !isfinite(pair->duration_s) ||
        pair->duration_s <= 1e-4f || pair->contact_s < 0.0f ||
        pair->contact_s > pair->duration_s) {
        *out_phase = 0.0f;
        *out_in_contact = 0;
        return 0;
    }
    rel = (double)elapsed_s - (double)pair->start_s;
    if (rel < 0.0) rel = 0.0;
    if (rel > (double)pair->duration_s) rel = (double)pair->duration_s;
    phase = rel / (double)pair->duration_s;
    *out_phase = (float)phase;
    *out_in_contact = (rel >= (double)pair->contact_s - 1e-4 &&
                       rel < (double)pair->duration_s - 1e-4) ? 1 : 0;
    return 1;
}

int am_paired_participant_pose(const AMPairedContact *pair,
                               const float local_offset[3], float local_yaw_rad,
                               float out_pos[3], float *out_yaw_rad)
{
    double c, s;
    int i;
    if (!pair || !local_offset || !out_pos || !out_yaw_rad) return 0;
    if (!pair->active || !pair->partner_ready || !isfinite(pair->anchor_yaw_rad) ||
        !isfinite(local_yaw_rad)) return 0;
    for (i = 0; i < 3; ++i) {
        if (!isfinite(pair->anchor[i]) || !isfinite(local_offset[i])) return 0;
    }
    c = cos((double)pair->anchor_yaw_rad);
    s = sin((double)pair->anchor_yaw_rad);
    out_pos[0] = (float)((double)pair->anchor[0] + c * local_offset[0] + s * local_offset[2]);
    out_pos[1] = (float)((double)pair->anchor[1] + local_offset[1]);
    out_pos[2] = (float)((double)pair->anchor[2] - s * local_offset[0] + c * local_offset[2]);
    *out_yaw_rad = pair->anchor_yaw_rad + local_yaw_rad;
    return 1;
}

void am_lod_config_default(AMLodConfig *cfg)
{
    if (!cfg) return;
    cfg->full_enter_m = 22.0f;
    cfg->full_exit_m = 26.0f;
    cfg->reduced_enter_m = 68.0f;
    cfg->reduced_exit_m = 74.0f;
    cfg->max_full_rigs = 14;
}

AMLodTier am_lod_select(const AMLodConfig *cfg, AMLodTier prev,
                        float dist_m, int visible, int full_used)
{
    AMLodConfig def;
    float full_cap, red_cap;
    if (!visible || !isfinite(dist_m) || dist_m < 0.0f) return AM_LOD_CULLED;
    if (!cfg) {
        am_lod_config_default(&def);
        cfg = &def;
    }
    full_cap = (prev == AM_LOD_FULL) ? cfg->full_exit_m : cfg->full_enter_m;
    red_cap = (prev == AM_LOD_CULLED) ? cfg->reduced_enter_m : cfg->reduced_exit_m;
    if (dist_m <= full_cap && (cfg->max_full_rigs <= 0 || full_used < cfg->max_full_rigs)) {
        return AM_LOD_FULL;
    }
    if (dist_m <= red_cap) {
        return AM_LOD_REDUCED;
    }
    return AM_LOD_CULLED;
}

int am_lod_needs_reentry_blend(AMLodTier prev, AMLodTier next)
{
    return (prev == AM_LOD_CULLED && next != AM_LOD_CULLED) ? 1 : 0;
}

static float wrap_angle_pi(float a)
{
    const float two_pi = 6.2831853071795864769f;
    const float pi = 3.14159265358979323846f;
    a = fmodf(a + pi, two_pi);
    if (a < 0.0f) a += two_pi;
    return a - pi;
}

static int sample_root_at(const float *pos_x, const float *pos_z, const float *yaw_rad,
                           int frame_count, float fpos, int loop,
                           float *ox, float *oz, float *oyaw)
{
    int n = frame_count - 1;
    if (!isfinite(fpos)) return 0;
    if (loop && n > 0) {
        float cycles = floorf(fpos / (float)n);
        float rem = fpos - cycles * (float)n;
        int i0, i1;
        /* Float cancellation can leave rem outside the cycle for large fpos.
         * Check before the conversion and before indexing caller arrays. */
        if (!isfinite(rem) || rem < 0.0f || (double)rem >= (double)n) return 0;
        i0 = (int)floorf(rem);
        i1 = i0 + 1;
        float t = rem - (float)i0;
        float dx_cycle = pos_x[n] - pos_x[0];
        float dz_cycle = pos_z[n] - pos_z[0];
        float dy_cycle = yaw_rad ? wrap_angle_pi(yaw_rad[n] - yaw_rad[0]) : 0.0f;
        float y0 = yaw_rad ? yaw_rad[i0] : 0.0f;
        float y1 = yaw_rad ? yaw_rad[i1] : 0.0f;
        *ox = pos_x[i0] + (pos_x[i1] - pos_x[i0]) * t + cycles * dx_cycle;
        *oz = pos_z[i0] + (pos_z[i1] - pos_z[i0]) * t + cycles * dz_cycle;
        *oyaw = y0 + wrap_angle_pi(y1 - y0) * t + cycles * dy_cycle;
        return 1;
    }
    if (fpos <= 0.0f || n <= 0) {
        *ox = pos_x[0]; *oz = pos_z[0]; *oyaw = yaw_rad ? yaw_rad[0] : 0.0f;
        return 1;
    }
    if ((double)fpos >= (double)n) {
        *ox = pos_x[n]; *oz = pos_z[n]; *oyaw = yaw_rad ? yaw_rad[n] : 0.0f;
        return 1;
    }
    {
        int i0 = (int)floorf(fpos);
        int i1 = i0 + 1;
        float t = fpos - (float)i0;
        float y0 = yaw_rad ? yaw_rad[i0] : 0.0f;
        float y1 = yaw_rad ? yaw_rad[i1] : 0.0f;
        *ox = pos_x[i0] + (pos_x[i1] - pos_x[i0]) * t;
        *oz = pos_z[i0] + (pos_z[i1] - pos_z[i0]) * t;
        *oyaw = y0 + wrap_angle_pi(y1 - y0) * t;
    }
    return 1;
}

int am_extract_root_trajectory(float out_traj[15],
                               const float *pos_x, const float *pos_z,
                               const float *yaw_rad, int frame_count,
                               int frame_idx, float fps, int loop,
                               int *out_is_authored_planar)
{
    const float times[3] = {0.2f, 0.4f, 0.6f};
    float tmp[15];
    float max_disp = 0.0f, total_disp = 0.0f;
    int i;
    if (!out_traj || !pos_x || !pos_z || frame_count < 2 ||
        frame_idx < 0 || frame_idx >= frame_count || !isfinite(fps) || fps <= 0.0f) {
        return 0;
    }
    for (i = 0; i < frame_count; ++i) {
        if (!isfinite(pos_x[i]) || !isfinite(pos_z[i]) ||
            (yaw_rad && !isfinite(yaw_rad[i]))) {
            return 0;
        }
        {
            float d = hypotf(pos_x[i] - pos_x[0], pos_z[i] - pos_z[0]);
            if (d > max_disp) max_disp = d;
        }
    }
    total_disp = hypotf(pos_x[frame_count - 1] - pos_x[0],
                        pos_z[frame_count - 1] - pos_z[0]);
    if (!loop && total_disp < max_disp) total_disp = max_disp;

    if (total_disp < 0.05f) {
        for (i = 0; i < 9; ++i) tmp[i] = 0.0f;
        for (i = 0; i < 3; ++i) {
            tmp[9 + i * 2] = 0.0f;
            tmp[10 + i * 2] = 1.0f;
        }
        memcpy(out_traj, tmp, sizeof tmp);
        if (out_is_authored_planar) *out_is_authored_planar = 0;
        return 1;
    }

    {
        float x0 = pos_x[frame_idx], z0 = pos_z[frame_idx];
        float y0 = yaw_rad ? yaw_rad[frame_idx] : 0.0f;
        float sy = am_sinf(y0), cy = am_cosf(y0);
        float xb, zb, yb, xa, za, ya, span_s;
        if (loop) {
            if (!sample_root_at(pos_x, pos_z, yaw_rad, frame_count, (float)frame_idx - 1.0f, 1, &xb, &zb, &yb) ||
                !sample_root_at(pos_x, pos_z, yaw_rad, frame_count, (float)frame_idx + 1.0f, 1, &xa, &za, &ya)) return 0;
            span_s = 2.0f / fps;
        } else {
            int ib = frame_idx > 0 ? frame_idx - 1 : 0;
            int ia = frame_idx + 1 < frame_count ? frame_idx + 1 : frame_count - 1;
            xb = pos_x[ib]; zb = pos_z[ib]; yb = yaw_rad ? yaw_rad[ib] : 0.0f;
            xa = pos_x[ia]; za = pos_z[ia]; ya = yaw_rad ? yaw_rad[ia] : 0.0f;
            span_s = (float)(ia - ib) / fps;
            if (span_s <= 0.0f) return 0;
        }
        {
            float wx = (xa - xb) / span_s, wz = (za - zb) / span_s;
            tmp[0] = wx * cy - wz * sy;
            tmp[1] = wx * sy + wz * cy;
            tmp[2] = wrap_angle_pi(ya - yb) / span_s;
        }
        for (i = 0; i < 3; ++i) {
            float xt, zt, yt, dx, dz, dy;
            if (!sample_root_at(pos_x, pos_z, yaw_rad, frame_count,
                                (float)frame_idx + times[i] * fps, loop, &xt, &zt, &yt)) return 0;
            dx = xt - x0;
            dz = zt - z0;
            dy = wrap_angle_pi(yt - y0);
            tmp[3 + i * 2] = dx * cy - dz * sy;
            tmp[4 + i * 2] = dx * sy + dz * cy;
            tmp[9 + i * 2] = am_sinf(dy);
            tmp[10 + i * 2] = am_cosf(dy);
        }
    }
    for (i = 0; i < 15; ++i) if (!isfinite(tmp[i])) return 0;
    memcpy(out_traj, tmp, sizeof tmp);
    if (out_is_authored_planar) *out_is_authored_planar = 1;
    return 1;
}

int am_build_clip_features(float out[AM_DIMENSIONS], const float foot[8],
                           const float *pos_x, const float *pos_z,
                           const float *yaw_rad, int frame_count,
                           int frame_idx, float fps, int loop,
                           float time_to_contact, int *out_is_authored_planar)
{
    float tmp[AM_DIMENSIONS];
    int i;
    if (!out || !foot || !isfinite(time_to_contact) || time_to_contact < 0.0f) return 0;
    for (i = 0; i < 8; ++i) {
        if (!isfinite(foot[i])) return 0;
        tmp[i] = foot[i];
    }
    if (!am_extract_root_trajectory(tmp + 8, pos_x, pos_z, yaw_rad,
                                    frame_count, frame_idx, fps, loop,
                                    out_is_authored_planar)) {
        return 0;
    }
    tmp[23] = fminf(time_to_contact, AM_NO_CONTACT);
    for (i = 0; i < AM_DIMENSIONS; ++i) if (!isfinite(tmp[i])) return 0;
    memcpy(out, tmp, sizeof tmp);
    return 1;
}

/* ---- Rig helpers (#830) ---------------------------------------------------- */
enum { RIG_HALF, RIG_HALF_AT_BIND, RIG_TWIST, RIG_TOE, RIG_CURL };

static void rq_mul(const float a[4], const float b[4], float o[4])
{
    float x = a[3]*b[0] + a[0]*b[3] + a[1]*b[2] - a[2]*b[1];
    float y = a[3]*b[1] - a[0]*b[2] + a[1]*b[3] + a[2]*b[0];
    float z = a[3]*b[2] + a[0]*b[1] - a[1]*b[0] + a[2]*b[3];
    float w = a[3]*b[3] - a[0]*b[0] - a[1]*b[1] - a[2]*b[2];
    o[0] = x; o[1] = y; o[2] = z; o[3] = w;
}
static void rq_conj(const float a[4], float o[4]) { o[0] = -a[0]; o[1] = -a[1]; o[2] = -a[2]; o[3] = a[3]; }
static void rq_rot(const float q[4], const float v[3], float o[3])
{
    float tx = 2.0f*(q[1]*v[2] - q[2]*v[1]), ty = 2.0f*(q[2]*v[0] - q[0]*v[2]), tz = 2.0f*(q[0]*v[1] - q[1]*v[0]);
    float x = v[0] + q[3]*tx + q[1]*tz - q[2]*ty;
    float y = v[1] + q[3]*ty + q[2]*tx - q[0]*tz;
    float z = v[2] + q[3]*tz + q[0]*ty - q[1]*tx;
    o[0] = x; o[1] = y; o[2] = z;
}
static void rq_norm(float q[4])
{
    float n = sqrtf(q[0]*q[0] + q[1]*q[1] + q[2]*q[2] + q[3]*q[3]);
    if (n < 1e-8f) { q[0] = q[1] = q[2] = 0.0f; q[3] = 1.0f; return; }
    q[0] /= n; q[1] /= n; q[2] /= n; q[3] /= n;
}
/* Shortest-arc blend; helper blends never need more than this. */
static void rq_blend(const float a[4], const float b[4], float t, float o[4])
{
    float s = a[0]*b[0] + a[1]*b[1] + a[2]*b[2] + a[3]*b[3] < 0.0f ? -1.0f : 1.0f;
    int k;
    for (k = 0; k < 4; k++) o[k] = a[k]*(1.0f - t) + s*b[k]*t;
    rq_norm(o);
}
static void rq_axis(const float axis[3], float rad, float o[4])
{
    float s = sinf(rad*0.5f);
    o[0] = axis[0]*s; o[1] = axis[1]*s; o[2] = axis[2]*s; o[3] = cosf(rad*0.5f);
}
static int rig_find(int bones, AMBoneName name, const void *ctx, char side, const char *stem)
{
    int i;
    for (i = 0; i < bones; i++) {
        const char *n = name(ctx, i);
        int k = 0;
        if (!n || n[0] != side || n[1] != '_') continue;
        while (stem[k] && n[2 + k] == stem[k]) k++;
        if (!stem[k] && !n[2 + k]) return i;
    }
    return -1;
}
static int rig_find_plain(int bones, AMBoneName name, const void *ctx, const char *want)
{
    int i, k;
    for (i = 0; i < bones; i++) {
        const char *n = name(ctx, i);
        if (!n) continue;
        for (k = 0; want[k] && n[k] == want[k]; k++) {}
        if (!want[k] && !n[k]) return i;
    }
    return -1;
}
static void rig_add(AMRig *rig, int bone, int parent, int source, int kind, float amount, int side, int digit, int segment)
{
    AMRigHelper *h;
    if (bone < 0 || parent < 0 || source < 0 || rig->count >= AM_RIG_MAX_BONES) return;
    h = &rig->helper[rig->count++];
    h->bone = bone; h->parent = parent; h->source = source; h->kind = kind;
    h->amount = amount; h->side = side; h->digit = digit; h->segment = segment;
}

int am_rig_init(AMRig *rig, int bones, const float *bind, int stride, AMBoneName name, const void *context)
{
    int i, k, s, chest, hips;
    if (!rig || !bind || !name || stride < 7 || bones <= 0 || bones > AM_RIG_MAX_BONES) return -1;
    rig->count = 0;
    rig->bones = bones;
    for (i = 0; i < bones; i++) {
        for (k = 0; k < 7; k++) rig->bind[i][k] = bind[i*stride + k];
        rq_norm(&rig->bind[i][3]);
    }
    chest = rig_find_plain(bones, name, context, "chest");
    hips = rig_find_plain(bones, name, context, "hips");
    for (s = 0; s < 2; s++) {
        char c = s ? 'R' : 'L', stem[5] = "f0_0";
        int d, g;
        int arm = rig_find(bones, name, context, c, "arm"), fore = rig_find(bones, name, context, c, "fore");
        int hand = rig_find(bones, name, context, c, "hand"), thigh = rig_find(bones, name, context, c, "thigh");
        int shin = rig_find(bones, name, context, c, "shin"), foot = rig_find(bones, name, context, c, "foot");
        rig_add(rig, rig_find(bones, name, context, c, "clav"), chest, arm, RIG_HALF_AT_BIND, 0.34f, s, 0, 0);
        rig_add(rig, rig_find(bones, name, context, c, "elbow"), arm, fore, RIG_HALF, 0.5f, s, 0, 0);
        rig_add(rig, rig_find(bones, name, context, c, "knee"), thigh, shin, RIG_HALF, 0.5f, s, 0, 0);
        rig_add(rig, rig_find(bones, name, context, c, "glute"), hips, thigh, RIG_HALF, 0.5f, s, 0, 0);
        rig_add(rig, rig_find(bones, name, context, c, "arm_tw"), chest, arm, RIG_HALF, 0.68f, s, 0, 0);
        rig_add(rig, rig_find(bones, name, context, c, "fore_tw"), fore, hand, RIG_TWIST, 0.60f, s, 0, 0);
        rig_add(rig, rig_find(bones, name, context, c, "toe"), foot, foot, RIG_TOE, 1.0f, s, 0, 0);
        for (d = 0; d < 5; d++) {
            int up = hand;
            for (g = 0; g < 3; g++) {
                stem[1] = (char)('0' + d); stem[3] = (char)('0' + g);
                i = rig_find(bones, name, context, c, stem);
                if (i < 0) break;
                rig_add(rig, i, up, hand, RIG_CURL, 1.0f, s, d, g);
                up = i;
            }
        }
    }
    return rig->count;
}

void am_rig_drive_default(AMRigDrive *drive)
{
    int s, d;
    if (!drive) return;
    for (s = 0; s < 2; s++) for (d = 0; d < 5; d++) drive->curl[s][d] = 0.16f + 0.04f*(float)d;
    drive->ground_y = 0.0f;
}

void am_rig_apply(const AMRig *rig, float *pose, int stride, const AMRigDrive *drive)
{
    /* degrees at curl 1; a closed hand turns about 220 degrees from knuckle to tip */
    static const float FINGER[3] = { 78.0f, 92.0f, 50.0f }, THUMB[3] = { 24.0f, 38.0f, 40.0f };
    int i, k;
    if (!rig || !pose || !drive || stride < 7) return;
    for (i = 0; i < rig->count; i++) {
        const AMRigHelper *h = &rig->helper[i];
        const float *bp = rig->bind[h->parent], *bs = rig->bind[h->source], *bh = rig->bind[h->bone];
        const float *pp = pose + h->parent*stride, *ps = pose + h->source*stride;
        float *out = pose + h->bone*stride;
        float inv[4], dp[4], ds[4], dq[4], off[3], anchor[3];
        rq_conj(bp + 3, inv); rq_mul(pp + 3, inv, dp); rq_norm(dp);      /* parent's turn away from bind */
        rq_conj(bs + 3, inv); rq_mul(ps + 3, inv, ds); rq_norm(ds);
        for (k = 0; k < 3; k++) off[k] = bh[k] - bp[k];
        rq_rot(dp, off, anchor);
        for (k = 0; k < 3; k++) anchor[k] += pp[k];                      /* rides on the parent unless told otherwise */
        for (k = 0; k < 4; k++) dq[k] = dp[k];
        if (h->kind == RIG_HALF || h->kind == RIG_HALF_AT_BIND) {
            rq_blend(dp, ds, h->amount, dq);
            if (h->kind == RIG_HALF) {
                for (k = 0; k < 3; k++) off[k] = bh[k] - bs[k];
                rq_rot(dq, off, anchor);
                for (k = 0; k < 3; k++) anchor[k] += ps[k];
            }
        } else if (h->kind == RIG_TWIST) {
            /* Only the part of the source's turn that is about this limb's own axis. */
            float rel[4], ax[3], n, d, tw[4], id[4] = { 0, 0, 0, 1 }, part[4];
            rq_conj(dp, inv); rq_mul(inv, ds, rel);
            for (k = 0; k < 3; k++) ax[k] = off[k];
            n = sqrtf(ax[0]*ax[0] + ax[1]*ax[1] + ax[2]*ax[2]);
            if (n > 1e-5f) {
                for (k = 0; k < 3; k++) ax[k] /= n;
                d = rel[0]*ax[0] + rel[1]*ax[1] + rel[2]*ax[2];
                tw[0] = ax[0]*d; tw[1] = ax[1]*d; tw[2] = ax[2]*d; tw[3] = rel[3];
                rq_norm(tw);
                rq_blend(id, tw, h->amount, part);
                rq_mul(dp, part, dq);
            }
        } else if (h->kind == RIG_TOE) {
            static const float FWD[3] = { 0, 0, 1 }, X[3] = { 1, 0, 0 };
            float f[3], down, near, bend[4];
            rq_rot(dp, FWD, f);
            down = f[1] < 0.0f ? asinf(f[1] < -1.0f ? 1.0f : -f[1]) : 0.0f;
            near = 1.0f - (anchor[1] - drive->ground_y - 0.07f)/0.10f;
            near = near < 0.0f ? 0.0f : near > 1.0f ? 1.0f : near;
            if (down > 0.95f) down = 0.95f;
            rq_axis(X, -down*near*h->amount, bend);
            rq_mul(dp, bend, dq);
        } else if (h->kind == RIG_CURL) {
            static const float X[3] = { 1, 0, 0 };
            float c = drive->curl[h->side][h->digit], bend[4], q[4];
            c = c < 0.0f ? 0.0f : c > 1.2f ? 1.2f : c;
            rq_axis(X, c*(h->digit ? FINGER : THUMB)[h->segment]*0.01745329f, bend);
            rq_mul(dp, bh + 3, q);
            rq_mul(q, bend, out + 3);
            rq_norm(out + 3);
            for (k = 0; k < 3; k++) out[k] = anchor[k];
            continue;
        }
        rq_mul(dq, bh + 3, out + 3);
        rq_norm(out + 3);
        for (k = 0; k < 3; k++) out[k] = anchor[k];
    }
}
