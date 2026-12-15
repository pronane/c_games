/* motion_sidecar.c - #829: strict little reader for the generated sidecar.
 *
 * Only the schema's own keys are read; unknown keys are skipped. The file is
 * generated with sorted keys and plain string values, so the scanner needs no
 * full JSON parser: scoped key lookup + brace matching with string awareness.
 */
#include "motion_sidecar.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *ms_find(const char *b, const char *e, const char *s)
{
    size_t n = strlen(s);
    if ((size_t)(e - b) < n) return NULL;
    for (const char *p = b; p + n <= e; p++)
        if (memcmp(p, s, n) == 0) return p;
    return NULL;
}

/* Find "key" in [b,e) and return the start of its value (past ':'), or NULL. */
static const char *ms_key(const char *b, const char *e, const char *key, const char **vend)
{
    char pat[64];
    size_t k = strlen(key);
    if (k + 3 > sizeof pat) return NULL;
    pat[0] = '"';
    memcpy(pat + 1, key, k);
    pat[k + 1] = '"';
    pat[k + 2] = 0;
    const char *p = ms_find(b, e, pat);
    if (!p) return NULL;
    p += k + 2;
    while (p < e && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) p++;
    if (p >= e || *p != ':') return NULL;
    p++;
    while (p < e && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) p++;
    if (vend) *vend = e;
    return p;
}

static int ms_num(const char *p, float *out)
{
    char *end = NULL;
    double v = strtod(p, &end);
    if (end == p) return 0;
    *out = (float)v;
    return 1;
}

static int ms_str(const char *p, char *out, int cap)
{
    if (*p != '"') return 0;
    p++;
    int i = 0;
    while (*p && *p != '"' && i < cap - 1) {
        if (*p == '\\' && p[1]) p++;
        out[i++] = *p++;
    }
    out[i] = 0;
    return *p == '"';
}

/* p at '{' or '[': return the matching close; string-aware. */
static const char *ms_match(const char *p, const char *e)
{
    char open = *p, close = open == '{' ? '}' : ']';
    int depth = 0;
    for (; p < e; p++) {
        if (*p == '"') {
            p++;
            while (p < e && *p != '"') { if (*p == '\\' && p + 1 < e) p++; p++; }
            if (p >= e) return NULL;
        } else if (*p == open) depth++;
        else if (*p == close) { depth--; if (!depth) return p; }
    }
    return NULL;
}

/* Iteratively read children of an object: *cursor walks entries. Returns 1
 * while entries remain. Value spans are valid within [obj, close). */
static int ms_next(const char **cursor, const char *close,
                   char *key, int kcap, const char **v, const char **ve)
{
    const char *p = *cursor;
    while (p < close && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r' || *p == ',')) p++;
    if (p >= close || *p == '}') { *cursor = close; return 0; }
    const char *ks = p;
    if (*ks != '"' || !ms_str(ks, key, kcap)) { *cursor = close; return 0; }
    p = ks + strlen(key) + 2;
    while (p < close && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) p++;
    if (p >= close || *p != ':') { *cursor = close; return 0; }
    p++;
    while (p < close && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) p++;
    const char *vstart = p, *vend;
    if (*p == '{' || *p == '[') {
        const char *m = ms_match(p, close);
        if (!m) { *cursor = close; return 0; }
        vend = m + 1;
    } else {
        vend = vstart;
        while (vend < close && *vend != ',' && *vend != '}') vend++;
    }
    *v = vstart;
    *ve = vend;
    *cursor = vend;
    return 1;
}

static int contact_kind(const char *s)
{
    if (!strcmp(s, "foot")) return 1;
    if (!strcmp(s, "hand")) return 2;
    if (!strcmp(s, "hand_reach")) return 3;
    if (!strcmp(s, "head_reach")) return 4;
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

    if (ok) {
        v = ms_key(root, e, "stride_limit", NULL);
        if (!v || *v != '{') ok = 0;
        else {
            close = ms_match(v, e);
            if (!close) ok = 0;
            else {
                const char *q;
                q = ms_key(v, close, "scale_max", NULL); if (q) ms_num(q, &ms.stride_scale_max);
                q = ms_key(v, close, "speed_min_mps", NULL); if (q) ms_num(q, &ms.stride_speed_min);
                q = ms_key(v, close, "speed_ref_mps", NULL); if (q) ms_num(q, &ms.stride_speed_ref);
            }
        }
    }
    if (ok) {
        v = ms_key(root, e, "ball", NULL);
        if (!v || *v != '{') ok = 0;
        else {
            close = ms_match(v, e);
            if (!close) ok = 0;
            else {
                const char *q;
                q = ms_key(v, close, "radius_m", NULL); if (q) ms_num(q, &ms.ball_radius);
                q = ms_key(v, close, "clearance_m", NULL); if (q) ms_num(q, &ms.ball_clearance);
            }
        }
    }
    if (ok) {
        v = ms_key(root, e, "fingers_indexes", NULL);
        if (!v || *v != '{') ok = 0;
        else {
            close = ms_match(v, e);
            if (!close) ok = 0;
            else for (int hand = 0; hand < 2 && ok; hand++) {
                const char *hv = ms_key(v, close, hand ? "right" : "left", NULL);
                const char *he = close;
                if (!hv || *hv != '{') { ok = 0; break; }
                he = ms_match(hv, close);
                if (!he) { ok = 0; break; }
                /* walk the hand object's children; group keys ("middle") share
                 * names with phalange keys ("middle"), so plain key search is
                 * ambiguous and iteration is required. */
                const char *cur = hv + 1;
                char gkey[24];
                const char *gv, *ge;
                while (ok && ms_next(&cur, he, gkey, sizeof gkey, &gv, &ge)) {
                    int gi = -1;
                    for (int g = 0; g < 5; g++)
                        if (strcmp(gkey, FINGER_GROUP[g]) == 0) gi = g;
                    if (gi < 0 || *gv != '{') continue;
                    const char *gobj = ms_match(gv, he);
                    if (!gobj) continue;
                    const char *q;
                    float tmp;
                    q = ms_key(gv, gobj, "proximal", NULL); if (q && ms_num(q, &tmp)) ms.fingers[hand][gi][0] = (int)tmp;
                    q = ms_key(gv, gobj, "middle", NULL); if (q && ms_num(q, &tmp)) ms.fingers[hand][gi][1] = (int)tmp;
                    q = ms_key(gv, gobj, "distal", NULL); if (q && ms_num(q, &tmp)) ms.fingers[hand][gi][2] = (int)tmp;
                }
                for (int g = 0; g < 5 && ok; g++)
                    if (ms.fingers[hand][g][0] <= 0) ok = 0;
            }
        }
    }
    if (ok) {
        v = ms_key(root, e, "actions", NULL);
        if (!v || *v != '{') ok = 0;
        else {
            close = ms_match(v, e);
            if (!close) ok = 0;
            else {
                cur = v + 1;
                char key[32];
                while (ms_next(&cur, close, key, sizeof key, &v, &ve)) {
                    if (ms.n_actions >= MS_MAX_ACTIONS || *v != '{') continue;
                    const char *ae = ms_match(v, close);
                    if (!ae) continue;
                    int i = ms.n_actions++;
                    snprintf(ms.action_name[i], sizeof ms.action_name[i], "%.15s", key);
                    const char *q;
                    q = ms_key(v, ae, "clip", NULL); if (q) ms_str(q, ms.action_clip[i], sizeof ms.action_clip[i]);
                    q = ms_key(v, ae, "start_s", NULL); if (q) ms_num(q, &ms.action_start[i]);
                    q = ms_key(v, ae, "end_s", NULL); if (q) ms_num(q, &ms.action_end[i]);
                    q = ms_key(v, ae, "rate", NULL); if (q) ms_num(q, &ms.action_rate[i]);
                    q = ms_key(v, ae, "contact", NULL);
                    if (q && *q == '"') { char s[24]; if (ms_str(q, s, sizeof s)) ms.action_contact[i] = contact_kind(s); }
                    q = ms_key(v, ae, "contact_frame", NULL);
                    if (q) { float tmp; if (ms_num(q, &tmp)) ms.action_contact_frame[i] = (int)tmp; }
                    q = ms_key(v, ae, "contact_bone", NULL); if (q) ms_str(q, ms.action_contact_bone[i], sizeof ms.action_contact_bone[i]);
                }
            }
        }
    }

    free(text);
    if (!ok || ms.n_actions <= 0) return 0;
    ms.valid = 1;
    *out = ms;
    return 1;
}
