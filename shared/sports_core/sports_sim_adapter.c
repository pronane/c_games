#include "sports_sim_adapter.h"
#include "ball_physics.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int set_report(SportsValidationReport *out, SportsValidationError code, int idx, const char *field)
{
    if (out) {
        out->code = code;
        out->player_index = idx;
        out->field = field;
    }
    return code == SPORTS_VALID_OK;
}

static uint32_t float_bits(float v)
{
    uint32_t u = 0;
    if (v == 0.0f) v = 0.0f; /* canonicalize -0.0f to +0.0f */
    memcpy(&u, &v, sizeof(u));
    return u;
}

static float bits_float(uint32_t u)
{
    float v = 0.0f;
    memcpy(&v, &u, sizeof(v));
    return v;
}

static void write_u32_le(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static uint32_t read_u32_le(const uint8_t *p)
{
    return (uint32_t)p[0]
         | ((uint32_t)p[1] << 8)
         | ((uint32_t)p[2] << 16)
         | ((uint32_t)p[3] << 24);
}

static uint64_t fnv1a_bytes(uint64_t h, const uint8_t *data, size_t n)
{
    size_t i;
    for (i = 0; i < n; ++i) {
        h ^= (uint64_t)data[i];
        h *= 1099511628211ULL;
    }
    return h;
}

static uint64_t fnv1a_u32(uint64_t h, uint32_t v)
{
    uint8_t b[4];
    write_u32_le(b, v);
    return fnv1a_bytes(h, b, 4);
}

int sports_sim_fixed_steps(float *accumulator, float dt, float fixed_dt, int max_steps)
{
    return sports_sim_step_budgeted(accumulator, dt, fixed_dt, max_steps, 0, NULL);
}

int sports_sim_frame(float *accumulator, float frame_dt, int paused, SportsStepReport *report)
{
    int dropped = 0;
    int steps = sports_sim_step_budgeted(accumulator, frame_dt, SPORTS_FIXED_DT,
                                         SPORTS_MAX_CATCHUP_STEPS, paused, &dropped);
    if (report) {
        report->steps = steps;
        report->dropped_steps = dropped;
        report->dropped_seconds = (float)dropped * SPORTS_FIXED_DT;
        report->paused = paused ? 1 : 0;
        report->accumulator = accumulator ? *accumulator : 0.0f;
    }
    return steps;
}

int sports_sim_overload_line(const SportsStepReport *report, char *buf, size_t cap)
{
    int n;
    if (!buf || cap == 0) return 0;
    buf[0] = '\0';
    if (!report || report->dropped_steps <= 0) return 0;
    n = snprintf(buf, cap,
                 "sports_sim: dropped %d ticks (%.3f s) after %d catch-up steps at %d Hz",
                 report->dropped_steps, (double)report->dropped_seconds,
                 report->steps, SPORTS_FIXED_HZ);
    return n > 0 ? n : 0;
}

int sports_sim_step_budgeted(float *accumulator, float dt, float fixed_dt,
                             int max_steps, int paused, int *dropped_steps)
{
    int steps = 0;
    int dropped = 0;
    if (dropped_steps) *dropped_steps = 0;
    if (!accumulator || !isfinite(*accumulator) || *accumulator < 0.0f) {
        if (accumulator && !isfinite(*accumulator)) *accumulator = 0.0f;
        return 0;
    }
    if (paused) return 0;
    if (!isfinite(dt) || !isfinite(fixed_dt) || dt <= 0.0f || fixed_dt <= 0.0f || max_steps <= 0) {
        return 0;
    }
    *accumulator += dt;
    while (*accumulator + 1e-6f >= fixed_dt && steps < max_steps) {
        *accumulator -= fixed_dt;
        if (*accumulator < 0.0f) *accumulator = 0.0f;
        steps++;
    }
    while (*accumulator + 1e-6f >= fixed_dt) {
        *accumulator -= fixed_dt;
        if (*accumulator < 0.0f) *accumulator = 0.0f;
        dropped++;
    }
    if (dropped_steps) *dropped_steps = dropped;
    return steps;
}

int sports_sim_validate_snapshot(const SportsSimSnapshot *snap, SportsValidationReport *out)
{
    int i, j, owner_found = 0;
    float margin = 25.0f;
    if (!snap) return set_report(out, SPORTS_VALID_NULL, -1, "snap");
    if (snap->contract_version != SPORTS_CONTRACTS_VERSION ||
        snap->field.contract_version != SPORTS_CONTRACTS_VERSION) {
        return set_report(out, SPORTS_VALID_BAD_VERSION, -1, "contract_version");
    }
    if (!isfinite(snap->sim_time) || snap->sim_time < 0.0f ||
        !isfinite(snap->ball_x) || !isfinite(snap->ball_y) || !isfinite(snap->ball_z) ||
        !isfinite(snap->ball_vx) || !isfinite(snap->ball_vy) || !isfinite(snap->ball_vz) ||
        !isfinite(snap->field.length) || !isfinite(snap->field.width) ||
        !isfinite(snap->field.origin_x_min) || !isfinite(snap->field.origin_x_max) ||
        !isfinite(snap->field.center_z)) {
        return set_report(out, SPORTS_VALID_NON_FINITE, -1, "ball_or_field");
    }
    if (snap->team_goals[0] < 0 || snap->team_goals[1] < 0 ||
        snap->team_points[0] < 0 || snap->team_points[1] < 0) {
        return set_report(out, SPORTS_VALID_BAD_SCORE, -1, "team_score");
    }
    if (snap->player_count < 0 || snap->player_count > SPORTS_MAX_SNAPSHOT_PLAYERS) {
        return set_report(out, SPORTS_VALID_BAD_PLAYER_COUNT, -1, "player_count");
    }
    if ((snap->ball_owner_team == -1) != (snap->ball_owner_slot == -1)) {
        return set_report(out, SPORTS_VALID_BAD_POSSESSION, -1, "ball_owner");
    }
    if (snap->ball_owner_team != -1 &&
        (snap->ball_owner_team < 0 || snap->ball_owner_team > 1 || snap->ball_owner_slot < 0)) {
        return set_report(out, SPORTS_VALID_BAD_POSSESSION, -1, "ball_owner");
    }

    for (i = 0; i < snap->player_count; ++i) {
        const SportsPlayerSnapshot *p = &snap->players[i];
        if (!isfinite(p->x) || !isfinite(p->z) ||
            !isfinite(p->facing_x) || !isfinite(p->facing_z) ||
            !isfinite(p->stamina) || p->stamina < 0.0f) {
            return set_report(out, SPORTS_VALID_NON_FINITE, i, "player_kinematics");
        }
        if (p->team < 0 || p->team > 1 || p->slot < 0) {
            return set_report(out, SPORTS_VALID_DUPLICATE_PLAYER, i, "team_slot");
        }
        if (!p->off_field) {
            float half_w = snap->field.width * 0.5f + margin;
            if (p->x < snap->field.origin_x_min - margin ||
                p->x > snap->field.origin_x_max + margin ||
                fabsf(p->z - snap->field.center_z) > half_w) {
                return set_report(out, SPORTS_VALID_OUT_OF_BOUNDS, i, "player_pos");
            }
        }
        for (j = i + 1; j < snap->player_count; ++j) {
            if (snap->players[j].team == p->team && snap->players[j].slot == p->slot) {
                return set_report(out, SPORTS_VALID_DUPLICATE_PLAYER, j, "team_slot");
            }
        }
        if (snap->ball_owner_team == p->team && snap->ball_owner_slot == p->slot) {
            if (p->off_field) {
                return set_report(out, SPORTS_VALID_BAD_POSSESSION, i, "off_field_owner");
            }
            owner_found = 1;
        }
    }
    if (snap->ball_owner_team != -1 && !owner_found) {
        return set_report(out, SPORTS_VALID_BAD_POSSESSION, -1, "dangling_owner");
    }
    return set_report(out, SPORTS_VALID_OK, -1, NULL);
}

uint64_t sports_sim_snapshot_hash(const SportsSimSnapshot *snap)
{
    uint64_t h = 14695981039346656037ULL;
    int i, count;
    if (!snap) return 0ULL;
    h = fnv1a_u32(h, snap->contract_version);
    h = fnv1a_u32(h, (uint32_t)snap->field.sport);
    h = fnv1a_u32(h, float_bits(snap->sim_time));
    h = fnv1a_u32(h, (uint32_t)snap->half);
    h = fnv1a_u32(h, (uint32_t)snap->ball_owner_team);
    h = fnv1a_u32(h, (uint32_t)snap->ball_owner_slot);
    h = fnv1a_u32(h, float_bits(snap->ball_x));
    h = fnv1a_u32(h, float_bits(snap->ball_y));
    h = fnv1a_u32(h, float_bits(snap->ball_z));
    h = fnv1a_u32(h, float_bits(snap->ball_vx));
    h = fnv1a_u32(h, float_bits(snap->ball_vy));
    h = fnv1a_u32(h, float_bits(snap->ball_vz));
    h = fnv1a_u32(h, (uint32_t)snap->ball_in_flight);
    h = fnv1a_u32(h, (uint32_t)snap->team_goals[0]);
    h = fnv1a_u32(h, (uint32_t)snap->team_goals[1]);
    h = fnv1a_u32(h, (uint32_t)snap->team_points[0]);
    h = fnv1a_u32(h, (uint32_t)snap->team_points[1]);
    count = snap->player_count;
    if (count < 0) count = 0;
    if (count > SPORTS_MAX_SNAPSHOT_PLAYERS) count = SPORTS_MAX_SNAPSHOT_PLAYERS;
    h = fnv1a_u32(h, (uint32_t)count);
    for (i = 0; i < count; ++i) {
        const SportsPlayerSnapshot *p = &snap->players[i];
        h = fnv1a_u32(h, (uint32_t)p->team);
        h = fnv1a_u32(h, (uint32_t)p->slot);
        h = fnv1a_u32(h, float_bits(p->x));
        h = fnv1a_u32(h, float_bits(p->z));
        h = fnv1a_u32(h, float_bits(p->facing_x));
        h = fnv1a_u32(h, float_bits(p->facing_z));
        h = fnv1a_u32(h, float_bits(p->stamina));
        h = fnv1a_u32(h, (uint32_t)p->off_field);
    }
    return h;
}

size_t sports_sim_snapshot_serialized_size(int player_count)
{
    if (player_count < 0 || player_count > SPORTS_MAX_SNAPSHOT_PLAYERS) return 0;
    /* Header(8) + Field(40) + Match(64) + Players(32 * player_count) */
    return 8u + 40u + 64u + (size_t)player_count * 32u;
}

size_t sports_sim_snapshot_serialize(const SportsSimSnapshot *snap, uint8_t *buf, size_t cap)
{
    size_t need, off = 0;
    int i;
    if (!snap || !buf || snap->player_count < 0 || snap->player_count > SPORTS_MAX_SNAPSHOT_PLAYERS) return 0;
    if (snap->contract_version != SPORTS_CONTRACTS_VERSION) return 0;
    need = sports_sim_snapshot_serialized_size(snap->player_count);
    if (cap < need) return 0;

    write_u32_le(buf + off, SPORTS_SNAPSHOT_MAGIC); off += 4;
    write_u32_le(buf + off, snap->contract_version); off += 4;

    write_u32_le(buf + off, snap->field.contract_version); off += 4;
    write_u32_le(buf + off, (uint32_t)snap->field.sport); off += 4;
    write_u32_le(buf + off, float_bits(snap->field.length)); off += 4;
    write_u32_le(buf + off, float_bits(snap->field.width)); off += 4;
    write_u32_le(buf + off, float_bits(snap->field.origin_x_min)); off += 4;
    write_u32_le(buf + off, float_bits(snap->field.origin_x_max)); off += 4;
    write_u32_le(buf + off, float_bits(snap->field.center_z)); off += 4;
    write_u32_le(buf + off, float_bits(snap->field.scoring_arc)); off += 4;
    write_u32_le(buf + off, float_bits(snap->field.restart_line)); off += 4;
    write_u32_le(buf + off, float_bits(snap->field.clearance_radius)); off += 4;

    write_u32_le(buf + off, float_bits(snap->sim_time)); off += 4;
    write_u32_le(buf + off, (uint32_t)snap->half); off += 4;
    write_u32_le(buf + off, (uint32_t)snap->ball_owner_team); off += 4;
    write_u32_le(buf + off, (uint32_t)snap->ball_owner_slot); off += 4;
    write_u32_le(buf + off, float_bits(snap->ball_x)); off += 4;
    write_u32_le(buf + off, float_bits(snap->ball_y)); off += 4;
    write_u32_le(buf + off, float_bits(snap->ball_z)); off += 4;
    write_u32_le(buf + off, float_bits(snap->ball_vx)); off += 4;
    write_u32_le(buf + off, float_bits(snap->ball_vy)); off += 4;
    write_u32_le(buf + off, float_bits(snap->ball_vz)); off += 4;
    write_u32_le(buf + off, (uint32_t)snap->ball_in_flight); off += 4;
    write_u32_le(buf + off, (uint32_t)snap->team_goals[0]); off += 4;
    write_u32_le(buf + off, (uint32_t)snap->team_goals[1]); off += 4;
    write_u32_le(buf + off, (uint32_t)snap->team_points[0]); off += 4;
    write_u32_le(buf + off, (uint32_t)snap->team_points[1]); off += 4;
    write_u32_le(buf + off, (uint32_t)snap->player_count); off += 4;

    for (i = 0; i < snap->player_count; ++i) {
        const SportsPlayerSnapshot *p = &snap->players[i];
        write_u32_le(buf + off, (uint32_t)p->team); off += 4;
        write_u32_le(buf + off, (uint32_t)p->slot); off += 4;
        write_u32_le(buf + off, float_bits(p->x)); off += 4;
        write_u32_le(buf + off, float_bits(p->z)); off += 4;
        write_u32_le(buf + off, float_bits(p->facing_x)); off += 4;
        write_u32_le(buf + off, float_bits(p->facing_z)); off += 4;
        write_u32_le(buf + off, float_bits(p->stamina)); off += 4;
        write_u32_le(buf + off, (uint32_t)p->off_field); off += 4;
    }
    return off;
}

int sports_sim_snapshot_deserialize(const uint8_t *buf, size_t len, SportsSimSnapshot *out)
{
    SportsSimSnapshot tmp;
    size_t off = 0, expect;
    uint32_t magic, ver;
    int i, pcount;
    if (!buf || !out || len < sports_sim_snapshot_serialized_size(0)) return 0;

    magic = read_u32_le(buf + off); off += 4;
    ver = read_u32_le(buf + off); off += 4;
    if (magic != SPORTS_SNAPSHOT_MAGIC || ver != SPORTS_CONTRACTS_VERSION) return 0;

    memset(&tmp, 0, sizeof(tmp));
    tmp.contract_version = ver;
    tmp.field.contract_version = read_u32_le(buf + off); off += 4;
    tmp.field.sport = (SportsSportId)(int32_t)read_u32_le(buf + off); off += 4;
    tmp.field.length = bits_float(read_u32_le(buf + off)); off += 4;
    tmp.field.width = bits_float(read_u32_le(buf + off)); off += 4;
    tmp.field.origin_x_min = bits_float(read_u32_le(buf + off)); off += 4;
    tmp.field.origin_x_max = bits_float(read_u32_le(buf + off)); off += 4;
    tmp.field.center_z = bits_float(read_u32_le(buf + off)); off += 4;
    tmp.field.scoring_arc = bits_float(read_u32_le(buf + off)); off += 4;
    tmp.field.restart_line = bits_float(read_u32_le(buf + off)); off += 4;
    tmp.field.clearance_radius = bits_float(read_u32_le(buf + off)); off += 4;

    tmp.sim_time = bits_float(read_u32_le(buf + off)); off += 4;
    tmp.half = (int32_t)read_u32_le(buf + off); off += 4;
    tmp.ball_owner_team = (int32_t)read_u32_le(buf + off); off += 4;
    tmp.ball_owner_slot = (int32_t)read_u32_le(buf + off); off += 4;
    tmp.ball_x = bits_float(read_u32_le(buf + off)); off += 4;
    tmp.ball_y = bits_float(read_u32_le(buf + off)); off += 4;
    tmp.ball_z = bits_float(read_u32_le(buf + off)); off += 4;
    tmp.ball_vx = bits_float(read_u32_le(buf + off)); off += 4;
    tmp.ball_vy = bits_float(read_u32_le(buf + off)); off += 4;
    tmp.ball_vz = bits_float(read_u32_le(buf + off)); off += 4;
    tmp.ball_in_flight = (int32_t)read_u32_le(buf + off); off += 4;
    tmp.team_goals[0] = (int32_t)read_u32_le(buf + off); off += 4;
    tmp.team_goals[1] = (int32_t)read_u32_le(buf + off); off += 4;
    tmp.team_points[0] = (int32_t)read_u32_le(buf + off); off += 4;
    tmp.team_points[1] = (int32_t)read_u32_le(buf + off); off += 4;
    pcount = (int32_t)read_u32_le(buf + off); off += 4;

    if (pcount < 0 || pcount > SPORTS_MAX_SNAPSHOT_PLAYERS) return 0;
    expect = sports_sim_snapshot_serialized_size(pcount);
    if (len < expect || off + (size_t)pcount * 32u != expect) return 0;
    tmp.player_count = pcount;

    for (i = 0; i < pcount; ++i) {
        SportsPlayerSnapshot *p = &tmp.players[i];
        p->team = (int32_t)read_u32_le(buf + off); off += 4;
        p->slot = (int32_t)read_u32_le(buf + off); off += 4;
        p->x = bits_float(read_u32_le(buf + off)); off += 4;
        p->z = bits_float(read_u32_le(buf + off)); off += 4;
        p->facing_x = bits_float(read_u32_le(buf + off)); off += 4;
        p->facing_z = bits_float(read_u32_le(buf + off)); off += 4;
        p->stamina = bits_float(read_u32_le(buf + off)); off += 4;
        p->off_field = (int32_t)read_u32_le(buf + off); off += 4;
    }

    if (!sports_sim_validate_snapshot(&tmp, NULL)) return 0;
    *out = tmp;
    return 1;
}

void sports_sim_step_ball_flight(float dt, float gravity, float ground_y,
                                 float *x, float *y, float *z,
                                 float *vx, float *vy, float *vz,
                                 float *curve, int *in_flight)
{
    /* #781: kept as the compatible entry point for callers that still speak in
     * (gravity, ground height, curve). The maths lives in ball_physics.c now;
     * this forwards with the parameter set that reproduces the shipped flight
     * exactly, which ball_physics_tests.c checks frame by frame. */
    SportsBallState ball;
    SportsBallParams params;

    if (!x || !y || !z || !vx || !vy || !vz || !in_flight) return;
    ball.x = *x;
    ball.y = *y;
    ball.z = *z;
    ball.vx = *vx;
    ball.vy = *vy;
    ball.vz = *vz;
    ball.spin = curve ? *curve : 0.0f;
    ball.in_flight = *in_flight;
    ball.tumble = 0.0f;

    params = sports_ball_params_legacy(gravity, ground_y);
    sports_ball_step(&ball, &params, SPORTS_BALL_SURFACE_GRASS, dt, 0.5f);

    *x = ball.x;
    *y = ball.y;
    *z = ball.z;
    *vx = ball.vx;
    *vy = ball.vy;
    *vz = ball.vz;
    if (curve) *curve = ball.spin;
    *in_flight = ball.in_flight;
}
