/* ai_acceptance.c - #831 per-sport tactical-model acceptance registry.
 * Fixed-schema parser for models/acceptance.json (see ai_acceptance.h).
 * Fails closed: no registry -> no accepted model, no ML modes. */
#include "ai_acceptance.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define AA_MAX_SPORTS 8
#define AA_NAME 32
#define AA_MODES 64

typedef struct {
    char sport[AA_NAME];
    char decision[AA_NAME];
    char model[AA_NAME];      /* empty = none accepted */
    char modes[AA_MODES];     /* comma list of allowed mode names */
    int loaded;
} aaEntry;

static aaEntry g_entries[AA_MAX_SPORTS];
static int g_count;
static int g_loaded;

static const char *find_key(const char *s, const char *key)
{
    char pat[64];
    const char *q;
    size_t n = strlen(key);
    if (n + 4 >= sizeof pat) return NULL;
    pat[0] = '"'; memcpy(pat + 1, key, n); pat[n + 1] = '"'; pat[n + 2] = '\0';
    q = strstr(s, pat);
    return q ? q + n + 2 : NULL;
}

static int copy_str(const char *v, char *out, size_t cap)
{
    size_t n = 0;
    if (!v) return 0;
    while (*v == ' ' || *v == '\t' || *v == '\n' || *v == '\r' || *v == ':') ++v;
    if (*v != '"') return 0;
    ++v;
    while (*v && *v != '"' && n + 1 < cap) out[n++] = *v++;
    out[n] = '\0';
    return *v == '"';
}

int ai_acceptance_load(const char *path)
{
    FILE *f;
    long len;
    char *buf;
    const char *p, *end;

    g_count = 0;
    g_loaded = 0;
    if (!path) return 0;
    f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    len = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (len <= 0 || len > 65536) { fclose(f); return 0; }
    buf = (char *)malloc((size_t)len + 1);
    if (!buf) { fclose(f); return 0; }
    if (fread(buf, 1, (size_t)len, f) != (size_t)len) { free(buf); fclose(f); return 0; }
    fclose(f);
    buf[len] = '\0';

    /* one entry per "sport": field inside the decisions array */
    p = buf;
    end = buf + len;
    while (g_count < AA_MAX_SPORTS && p < end) {
        const char *key = strstr(p, "\"sport\"");   /* entry start */
        const char *nkey;
        const char *s;
        const char *dec, *mod, *m, *modes;
        aaEntry *e;
        if (!key) break;
        nkey = strstr(key + 7, "\"sport\"");
        if (!nkey) nkey = end;
        s = key + 7;                               /* the sport value */
        e = &g_entries[g_count];
        memset(e, 0, sizeof *e);
        if (!copy_str(s, e->sport, sizeof e->sport)) { p = key + 7; continue; }
        dec = find_key(s, "decision");
        if (dec && dec < nkey) copy_str(dec, e->decision, sizeof e->decision);
        mod = find_key(s, "model");
        if (mod && mod < nkey) {
            if (strncmp(mod, "null", 4) == 0) e->model[0] = '\0';
            else copy_str(mod, e->model, sizeof e->model);
        }
        modes = find_key(s, "modes");
        if (modes && modes < nkey) {
            const char *q = strchr(modes, '[');
            const char *qe = q ? strchr(q, ']') : NULL;
            if (q && qe) {
                size_t n = 0;
                m = q;
                while (m < qe && n + 1 < sizeof e->modes) {
                    if (*m == '"') {
                        char word[16];
                        size_t wn = 0, wi = 0;
                        ++m;
                        while (m < qe && *m != '"' && wn + 1 < sizeof word) word[wn++] = *m++;
                        word[wn] = '\0';
                        if (n && n + 1 < sizeof e->modes) e->modes[n++] = ',';
                        while (word[wi] && n + 1 < sizeof e->modes) e->modes[n++] = word[wi++];
                    }
                    ++m;
                }
                e->modes[n] = '\0';
            }
        }
        e->loaded = 1;
        ++g_count;
        p = nkey;
    }
    free(buf);
    g_loaded = 1;
    return g_count > 0;
}

static const aaEntry *entry_for(const char *sport)
{
    int i;
    if (!g_loaded || !sport) return NULL;
    for (i = 0; i < g_count; ++i)
        if (g_entries[i].loaded && strcmp(g_entries[i].sport, sport) == 0)
            return &g_entries[i];
    return NULL;
}

const char *ai_acceptance_model(const char *sport)
{
    const aaEntry *e = entry_for(sport);
    return (e && e->model[0]) ? e->model : NULL;
}

int ai_acceptance_mode_ok(const char *sport, int ai_ml_mode)
{
    const aaEntry *e;
    static const char *const names[3] = { "rule", "learned", "hybrid" };
    if (ai_ml_mode <= 0) return 1;                    /* rule is always fine */
    if (ai_ml_mode > 2) return 0;
    e = entry_for(sport);
    if (!e || !e->model[0]) return 0;                 /* no accepted model */
    return strstr(e->modes, names[ai_ml_mode]) != NULL;
}

const char *ai_acceptance_decision(const char *sport)
{
    const aaEntry *e = entry_for(sport);
    return (e && e->decision[0]) ? e->decision : NULL;
}
