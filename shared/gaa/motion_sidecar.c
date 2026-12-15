/*
 * motion_sidecar.c — stdio-only reader for <model>.motion.json (#829).
 *
 * No JSON library: flat C-string scans are enough for the schema, which is
 * machine-written by sprite_forge/sforge/motion_sidecar.py and checked by
 * content_sha256. Keep the parser tolerant: any key may be absent (older or
 * sport-specific sidecars), and unknown keys are ignored (additive keys are
 * safe per the schema doc).
 */
#include "motion_sidecar.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>

/* ---- tiny JSON helpers (schema-scoped, not a general parser) ------------- */

static const char *ms_skip_ws(const char *p, const char *e)
{
    while (p < e && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r' || *p == ',')) p++;
    return p;
}

/* Value extent: string -> closing quote, object/array -> matched brace,
 * scalar -> end of token. */
static const char *ms_val_end(const char *v, const char *e)
{
    if (v >= e) return v;
    if (*v == '"') {
        const char *q = v + 1;
        while (q < e && *q != '"') {
            if (*q == '\\') q++;
            q++;
        }
        return q < e ? q + 1 : e;
    }
    if (*v == '{' || *v == '[') {
        char open = *v, close = (open == '{') ? '}' : ']';
        int depth = 1;
        const char *q = v + 1;
        while (q < e && depth) {
            if (*q == '"') {
                q++;
                while (q < e && *q != '"') {
                    if (*q == '\\') q++;
                    q++;
                }
            } else if (*q == open) depth++;
            else if (*q == close) depth--;
            q++;
        }
        return q;
    }
    const char *q = v;
    while (q < e && *q != ',' && *q != '}' && *q != ']' && *q != '\n') q++;
    return q;
}

/* Find "key" inside [p,e) and return a pointer to its value. `okey`
 * (optional) must also appear inside the value object — disambiguates names
 * shared by nested objects (e.g. finger group "middle"). */
static const char *ms_key(const char *p, const char *e, const char *key, const char *okey)
{
    size_t klen = strlen(key);
    const char *q = p;
    while (q + klen + 2 <= e) {
        if (*q == '"') {
            const char *qe = ms_val_end(q, e);
            if (qe - q - 2 == (ptrdiff_t)klen && !strncmp(q + 1, key, klen)) {
                const char *c = ms_skip_ws(qe, e);
                if (c < e && *c == ':') {
                    const char *v = ms_skip_ws(c + 1, e);
                    if (!okey) return v;
                    if (v < e && *v == '{') {
                        const char *close = ms_val_end(v, e);
                        if (ms_key(v + 1, close, okey, NULL)) return v;
                    }
                }
            }
            q = qe;
            continue;
        }
        q++;
    }
    return NULL;
}

static int ms_str(const char *v, char *out, size_t cap)
{
    if (!v || *v != '"' || cap == 0) return 0;
    const char *q = v + 1;
    size_t i = 0;
    while (*q && *q != '"' && i + 1 < cap) out[i++] = *q++;
    out[i] = 0;
    return *q == '"';
}

static int ms_num(const char *v, float *out)
{
    if (!v) return 0;
    char *end = NULL;
    float f = strtof(v, &end);
    if (end == v) return 0;
    *out = f;
    return 1;
}

/* next value in an array scan (items are objects or scalars) */
static int ms_next(const char **cursor, const char *close, const char **v, const char **ve)
{
    const char *q = ms_skip_ws(*cursor, close);
    if (q >= close || *q == ']' || *q == '}') return 0;
    const char *vstart = q;
    const char *vend = ms_val_end(vstart, close);
    if (vend <= vstart) return 0;
    *v = vstart;
    *ve = vend;
    *cursor = vend;
    return 1;
}

/* next "key": value pair in an object scan */
static int ms_kv(const char **cursor, const char *close,
                 const char **ks, const char **ke, const char **v, const char **ve)
{
    const char *q = ms_skip_ws(*cursor, close);
    if (q >= close || *q == '}' || *q != '"') return 0;
    const char *kstart = q;
    const char *kend = ms_val_end(q, close);
    q = ms_skip_ws(kend, close);
    if (q >= close || *q != ':') return 0;
    q = ms_skip_ws(q + 1, close);
    const char *vstart = q;
    const char *vend = ms_val_end(vstart, close);
    if (vend <= vstart) return 0;
    *ks = kstart; *ke = kend;
    *v = vstart; *ve = vend;
    *cursor = vend;
    return 1;
}

static int contact_kind(const char *s)
{
    if (!strcmp(s, "foot")) return 1;
    if (!strcmp(s, "hand")) return 2;
    if (!strcmp(s, "hand_reach")) return 3;
    if (!strcmp(s, "head_reach")) return 4;
    if (!strcmp(s, "hurley_bas")) return 5;
    return 0;
}

static const char FINGER_GROUP[5][8] = { "index", "middle", "ring", "pinky", "thumb" };

int motion_sidecar_load(const char *path, MotionSidecar *out)
{
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n <= 0 || n > 16 * 1024 * 1024) { fclose(f); return 0; }
    char *text = (char *)malloc((size_t)n + 1);
    if (!text) { fclose(f); return 0; }
    if (fread(text, 1, (size_t)n, f) != (size_t)n) { free(text); fclose(f); return 0; }
    fclose(f);
    text[n] = 0;
    const char *e = text + n;

    MotionSidecar ms;
    memset(&ms, 0, sizeof ms);
    for (int a = 0; a < MS_MAX_ACTIONS; a++) ms.action_contact_frame[a] = -1;
    int ok = 1;

    const char *root = text;
    const char *v, *ve, *cur, *close;

    /* schema */
    v = ms_key(root, e, "schema", NULL);
    if (!v || strncmp(v, "\"sforge.motion_sidecar/", 23) != 0) ok = 0;

    /* stride_limit — optional (absent when the game has no stride curve) */
    if (ok) {
        v = ms_key(root, e, "stride_limit", NULL);
        if (v && *v == '{') {
            close = ms_val_end(v, e);
            const char *q;
            q = ms_key(v, close, "scale_max", NULL);
            if (q) { ms_num(q, &ms.stride_scale_max); ms.has_stride = 1; }
            q = ms_key(v, close, "speed_min_mps", NULL); if (q) ms_num(q, &ms.stride_speed_min);
            q = ms_key(v, close, "speed_ref_mps", NULL); if (q) ms_num(q, &ms.stride_speed_ref);
        }
    }
    /* ball */
    if (ok) {
        v = ms_key(root, e, "ball", NULL);
        if (!v || *v != '{') ok = 0;
        else {
            close = ms_val_end(v, e);
            const char *q;
            q = ms_key(v, close, "radius_m", NULL); if (q) ms_num(q, &ms.ball_radius);
            q = ms_key(v, close, "clearance_m", NULL); if (q) ms_num(q, &ms.ball_clearance);
        }
    }
    /* sockets — optional array of {name, bone} */
    if (ok) {
        v = ms_key(root, e, "sockets", NULL);
        if (v && *v == '[') {
            close = ms_val_end(v, e);
            const char *scan = v + 1;
            const char *iv, *ive;
            while (ms_next(&scan, close, &iv, &ive) && ms.n_sockets < MS_MAX_SOCKETS) {
                if (*iv != '{') continue;
                const char *iclose = ms_val_end(iv, ive);
                const char *q;
                q = ms_key(iv, iclose, "name", NULL);
                if (q) ms_str(q, ms.socket_name[ms.n_sockets], sizeof ms.socket_name[0]);
                q = ms_key(iv, iclose, "bone", NULL);
                if (q) ms_str(q, ms.socket_bone[ms.n_sockets], sizeof ms.socket_bone[0]);
                if (ms.socket_name[ms.n_sockets][0] && ms.socket_bone[ms.n_sockets][0]) ms.n_sockets++;
            }
        }
    }
    /* rig — fingers optional (absent when the rig has no finger joints) */
    if (ok) {
        v = ms_key(root, e, "rig", NULL);
        if (!v || *v != '{') ok = 0;
        else {
            close = ms_val_end(v, e);
            const char *fin = ms_key(v, close, "fingers_indexes", NULL);
            if (fin && *fin == '{') {
                const char *fend = ms_val_end(fin, e);
                for (int side = 0; side < 2; side++) {
                    const char *sv = ms_key(fin, fend, side ? "right" : "left", NULL);
                    if (!sv || *sv != '{') continue;
                    const char *ge = ms_val_end(sv, e);
                    for (int g = 0; g < 5; g++) {
                        const char *gv = ms_key(sv, ge, FINGER_GROUP[g], "proximal");
                        if (!gv || *gv != '{') continue;
                        const char *gve = ms_val_end(gv, e);
                        const char *q;
                        float fi;
                        const char *seg[3] = { "proximal", "middle", "distal" };
                        for (int k = 0; k < 3; k++) {
                            q = ms_key(gv, gve, seg[k], NULL);
                            if (q && ms_num(q, &fi)) {
                                ms.fingers[side][g][k] = (int)fi;
                                ms.has_fingers = 1;
                            }
                        }
                    }
                }
            }
        }
    }
    /* actions — object of name -> row */
    if (ok) {
        v = ms_key(root, e, "actions", NULL);
        if (!v || *v != '{') ok = 0;
        else {
            close = ms_val_end(v, e);
            cur = v + 1;
            const char *ks, *ke, *xve;
            while (ok && ms_kv(&cur, close, &ks, &ke, &ve, &xve) && ms.n_actions < MS_MAX_ACTIONS) {
                char aname[MS_MAX_NAME];
                if (!ms_str(ks, aname, sizeof aname)) continue;
                if (*ve != '{') continue;
                const char *obje = ms_val_end(ve, e);
                int ai = ms.n_actions;
                snprintf(ms.action_name[ai], MS_MAX_NAME, "%s", aname);
                const char *p;
                p = ms_key(ve, obje, "clip", NULL); if (p) ms_str(p, ms.action_clip[ai], MS_MAX_NAME);
                p = ms_key(ve, obje, "start_s", NULL); if (p) ms_num(p, &ms.action_start[ai]);
                p = ms_key(ve, obje, "end_s", NULL); if (p) ms_num(p, &ms.action_end[ai]);
                p = ms_key(ve, obje, "rate", NULL); if (p) ms_num(p, &ms.action_rate[ai]);
                p = ms_key(ve, obje, "contact", NULL);
                if (p) {
                    char ck[24];
                    if (ms_str(p, ck, sizeof ck)) ms.action_contact[ai] = contact_kind(ck);
                }
                p = ms_key(ve, obje, "contact_frame", NULL);
                if (p) {
                    float ff;
                    if (ms_num(p, &ff)) ms.action_contact_frame[ai] = (int)ff;
                }
                p = ms_key(ve, obje, "contact_bone", NULL);
                if (p) ms_str(p, ms.action_contact_bone[ai], 24);
                ms.n_actions++;
            }
        }
    }
    if (!ok) { free(text); return 0; }
    *out = ms;
    out->valid = 1;
    free(text);
    return 1;
}
