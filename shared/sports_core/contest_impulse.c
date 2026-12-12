#include "contest_impulse.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* The maths, in the order the header specifies. */

static float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

SportsContestParams sports_contest_params(SportsContestKind kind)
{
    SportsContestParams p;
    p.restitution = 0.10f;
    p.friction = 0.55f;
    p.brace_mass_gain = 1.50f;
    p.default_mass_kg = 80.0f;
    p.max_impulse = 320.0f;
    p.stumble_speed_ref = 2.0f;

    switch (kind) {
    case SPORTS_CONTEST_HIGH_BALL:
        /* Two players arriving under a dropping ball: the winner is usually the
         * one who got there first, so the exchange is softer and the closing
         * speeds are lower. */
        p.restitution = 0.05f;
        p.friction = 0.35f;
        p.max_impulse = 240.0f;
        p.stumble_speed_ref = 2.5f;
        p.min_closing_speed = 0.40f;
        break;
    case SPORTS_CONTEST_TACKLE:
        /* A tackle ends a player's momentum by construction, so it is the
         * hardest contact of the three and the one most likely to slip. */
        p.restitution = 0.05f;
        p.friction = 0.80f;
        p.max_impulse = 420.0f;
        p.stumble_speed_ref = 3.0f;
        p.min_closing_speed = 1.20f;
        break;
    case SPORTS_CONTEST_SHOULDER:
    default:
        p.min_closing_speed = 0.80f;
        break;
    }
    return p;
}

static void result_zero(SportsContestResult *out)
{
    memset(out, 0, sizeof(*out));
}

int sports_contest_solve(const SportsContestParams *params, const SportsContestState *state,
                         SportsContestResult *out)
{
    float nx, nz, nlen, vn, closing;
    float m_self, m_other, inv_sum, j, jt, jt_need;
    float vtx, vtz, vt_len, tx, tz;
    float ix, iz, mass_self, mass_other;

    if (!params || !state || !out)
        return 0;
    result_zero(out);

    /* 1. Closing speed along the normal. */
    nlen = sqrtf(state->normal_x * state->normal_x + state->normal_z * state->normal_z);
    if (!(nlen > 1e-4f) || !isfinite(nlen))
        return 0;
    nx = state->normal_x / nlen;
    nz = state->normal_z / nlen;

    vn = (state->self.vx - state->other.vx) * nx + (state->self.vz - state->other.vz) * nz;
    closing = -vn;
    out->closing_speed = closing;
    if (!(closing > params->min_closing_speed) || !isfinite(closing))
        return 0;

    /* 2. Apparent mass: bracing changes the split, not the total. */
    mass_self = state->self.mass_kg > 0.0f ? state->self.mass_kg : params->default_mass_kg;
    mass_other = state->other.mass_kg > 0.0f ? state->other.mass_kg : params->default_mass_kg;
    if (!isfinite(mass_self) || !isfinite(mass_other))
        return 0;
    mass_self = clampf(mass_self, 1.0f, 500.0f);
    mass_other = clampf(mass_other, 1.0f, 500.0f);

    m_self = mass_self * (1.0f + clampf(state->self.brace, 0.0f, 1.0f) * fmaxf(params->brace_mass_gain, 0.0f));
    m_other = mass_other * (1.0f + clampf(state->other.brace, 0.0f, 1.0f) * fmaxf(params->brace_mass_gain, 0.0f));
    inv_sum = 1.0f / m_self + 1.0f / m_other;

    /* 3. Normal impulse, equal and opposite. */
    j = (1.0f + clampf(params->restitution, 0.0f, 1.0f)) * closing / inv_sum;
    if (!isfinite(j))
        return 0;
    if (params->max_impulse > 0.0f)
        j = fminf(j, params->max_impulse);

    /* 4. Tangential impulse, capped by friction: the slip that would be
     *    cancelled outright, limited to friction*j. */
    vtx = (state->self.vx - state->other.vx) - vn * nx;
    vtz = (state->self.vz - state->other.vz) - vn * nz;
    vt_len = sqrtf(vtx * vtx + vtz * vtz);
    if (vt_len > 1e-5f) {
        tx = vtx / vt_len;
        tz = vtz / vt_len;
        jt_need = vt_len / inv_sum;
        jt = fmaxf(params->friction, 0.0f) * j;
        if (jt < jt_need) {
            jt = fmaxf(jt, 0.0f);
            out->slipped = 1;
        } else {
            jt = jt_need;
        }
    } else {
        tx = 0.0f;
        tz = 0.0f;
        jt = 0.0f;
    }

    /* 5. Velocity change against the apparent masses, so an unbraced pair
     *    conserves momentum exactly and a braced one does not: the difference is
     *    the ground reaction the braced body leans into. Using the true masses
     *    here instead would make bracing *worse* for the braced player, which is
     *    the opposite of what bracing is for. */
    ix = j * nx + jt * tx;
    iz = j * nz + jt * tz;
    out->dv_self_x = ix / m_self;
    out->dv_self_z = iz / m_self;
    out->dv_other_x = -ix / m_other;
    out->dv_other_z = -iz / m_other;
    out->normal_impulse = j;

    /* 6. Disturbance for this body. */
    {
        float dv = sqrtf(out->dv_self_x * out->dv_self_x + out->dv_self_z * out->dv_self_z);
        float ref = params->stumble_speed_ref > 1e-3f ? params->stumble_speed_ref : 1e-3f;
        out->stumble = clampf(dv / ref, 0.0f, 1.0f);
    }

    out->contacted = 1;
    return 1;
}

/* Data-driven parameters. Same strictness as the ball loader: an unknown key is
 * an error rather than a silent default. */

static int parse_float(const char *value, size_t len, float *out)
{
    char buffer[64];
    char *end = NULL;
    double v;
    if (!value || !out || len == 0 || len >= sizeof(buffer))
        return 0;
    memcpy(buffer, value, len);
    buffer[len] = '\0';
    v = strtod(buffer, &end);
    if (end == buffer)
        return 0;
    while (*end == ' ' || *end == '\t' || *end == '\r')
        end++;
    if (*end != '\0')
        return 0;
    if (!isfinite(v))
        return 0;
    *out = (float)v;
    return 1;
}

static int apply_contest_key(SportsContestParams *p, const char *key, const char *value, size_t vlen)
{
    if (strcmp(key, "restitution") == 0)        return parse_float(value, vlen, &p->restitution);
    if (strcmp(key, "friction") == 0)           return parse_float(value, vlen, &p->friction);
    if (strcmp(key, "brace_mass_gain") == 0)    return parse_float(value, vlen, &p->brace_mass_gain);
    if (strcmp(key, "min_closing_speed") == 0)  return parse_float(value, vlen, &p->min_closing_speed);
    if (strcmp(key, "max_impulse") == 0)        return parse_float(value, vlen, &p->max_impulse);
    if (strcmp(key, "stumble_speed_ref") == 0)  return parse_float(value, vlen, &p->stumble_speed_ref);
    if (strcmp(key, "default_mass_kg") == 0)    return parse_float(value, vlen, &p->default_mass_kg);
    return 0;
}

static int section_index(const char *name)
{
    if (strcmp(name, "high_ball") == 0) return SPORTS_CONTEST_HIGH_BALL;
    if (strcmp(name, "shoulder") == 0)  return SPORTS_CONTEST_SHOULDER;
    if (strcmp(name, "tackle") == 0)    return SPORTS_CONTEST_TACKLE;
    return -1;
}

int sports_contest_params_parse(SportsContestParams out[3], const char *text)
{
    SportsContestParams work[3];
    const char *line;
    int applied = 0;
    int current = -1;

    if (!out || !text)
        return -1;
    for (int i = 0; i < 3; i++)
        work[i] = out[i];

    line = text;
    while (*line) {
        const char *end = strchr(line, '\n');
        const char *p = line;
        const char *eq;
        char key[64];
        size_t klen;

        if (!end)
            end = line + strlen(line);

        while (p < end && (*p == ' ' || *p == '\t' || *p == '\r'))
            p++;
        if (p >= end || *p == '#' || *p == '\0') {
            line = *end ? end + 1 : end;
            continue;
        }
        if (*p == '[') {
            const char *close = memchr(p, ']', (size_t)(end - p));
            char name[32];
            size_t nlen;
            int idx;
            if (!close) {
                return -1;
            }
            nlen = (size_t)(close - p - 1);
            if (nlen >= sizeof(name))
                return -1;
            memcpy(name, p + 1, nlen);
            name[nlen] = '\0';
            idx = section_index(name);
            if (idx < 0)
                return -1;
            current = idx;
            line = *end ? end + 1 : end;
            continue;
        }
        if (current < 0)
            return -1;    /* a key outside any section */
        eq = memchr(p, '=', (size_t)(end - p));
        if (!eq)
            return -1;
        klen = (size_t)(eq - p);
        while (klen > 0 && (p[klen - 1] == ' ' || p[klen - 1] == '\t'))
            klen--;
        if (klen == 0 || klen >= sizeof(key))
            return -1;
        memcpy(key, p, klen);
        key[klen] = '\0';
        if (!apply_contest_key(&work[current], key, eq + 1, (size_t)(end - (eq + 1))))
            return -1;
        applied++;
        line = *end ? end + 1 : end;
    }

    for (int i = 0; i < 3; i++)
        out[i] = work[i];
    return applied;
}
