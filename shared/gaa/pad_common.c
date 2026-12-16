#include "pad_common.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- configuration ------------------------------------------------------ */

void pad_config_default(PadConfig *c)
{
    int i;
    if (!c) return;
    memset(c, 0, sizeof *c);
    c->version = PAD_COMMON_VERSION;
    c->guid[0] = '\0';
    c->left.deadzone = 0.22f;      /* today's PAD_DEADZONE */
    c->left.outer = 1.0f;
    c->right.deadzone = 0.22f;
    c->right.outer = 1.0f;
    c->trigger_threshold = 0.5f;   /* today's axis > 0.5 = pressed */
    c->rumble_intensity = 1.0f;
    c->rumble_enabled = 1;
    for (i = 0; i < PAD_COMMON_BTNS; i++) c->bind[i] = (unsigned char)i;
}

int pad_config_rebind(PadConfig *c, int virtual_btn, int source)
{
    int other = -1, i;
    if (!c || virtual_btn < 0 || virtual_btn >= PAD_COMMON_BTNS) return -2;
    if (source < 0 || source >= PAD_SRC_COUNT) return -2;
    for (i = 0; i < PAD_COMMON_BTNS; i++)
        if (i != virtual_btn && c->bind[i] == source) { other = i; break; }
    if (other >= 0) c->bind[other] = c->bind[virtual_btn];   /* swap, never lose a source */
    c->bind[virtual_btn] = (unsigned char)source;
    return other;
}

int pad_config_conflicts(const PadConfig *c)
{
    int v, w, n = 0;
    if (!c) return 0;
    for (v = 0; v < PAD_COMMON_BTNS; v++)
        for (w = v + 1; w < PAD_COMMON_BTNS; w++)
            if (c->bind[v] == c->bind[w]) n++;
    return n;
}

int pad_config_save_text(const PadConfig *c, char *buf, size_t cap)
{
    size_t pos = 0;
    int i, n;
    if (!c || !buf || cap == 0) return 0;
    #define EMIT(...) do { \
        n = snprintf(buf + pos, cap - pos, __VA_ARGS__); \
        if (n < 0 || (size_t)n >= cap - pos) { buf[cap - 1] = '\0'; return (int)cap - 1; } \
        pos += (size_t)n; \
    } while (0)
    EMIT("pad_cfg_v1=%d\n", PAD_COMMON_VERSION);
    EMIT("guid=%s\n", c->guid);
    EMIT("dead_l=%.3f\nouter_l=%.3f\n", c->left.deadzone, c->left.outer);
    EMIT("dead_r=%.3f\nouter_r=%.3f\n", c->right.deadzone, c->right.outer);
    EMIT("trig=%.3f\nrumble=%.3f\nrumble_on=%d\n",
         c->trigger_threshold, c->rumble_intensity, c->rumble_enabled ? 1 : 0);
    EMIT("bind=");
    for (i = 0; i < PAD_COMMON_BTNS; i++) EMIT("%d%s", c->bind[i], i + 1 < PAD_COMMON_BTNS ? "," : "\n");
    #undef EMIT
    return (int)pos;
}

static const char *key_line(const char *text, const char *key)
{
    const char *p = strstr(text, key);
    return p ? p + strlen(key) : NULL;
}

int pad_config_load_text(PadConfig *c, const char *text)
{
    const char *p;
    char b[48];
    int i;
    if (!c) return 0;
    pad_config_default(c);                      /* defaults-first overlay */
    if (!text) return 1;
    if ((p = key_line(text, "guid="))) {
        for (i = 0; i < (int)sizeof c->guid - 1 && p[i] && p[i] != '\n' && p[i] != '\r'; i++) c->guid[i] = p[i];
        c->guid[i] = '\0';
    }
    if ((p = key_line(text, "dead_l=")) && sscanf(p, "%47s", b) == 1) c->left.deadzone = (float)atof(b);
    if ((p = key_line(text, "outer_l=")) && sscanf(p, "%47s", b) == 1) c->left.outer = (float)atof(b);
    if ((p = key_line(text, "dead_r=")) && sscanf(p, "%47s", b) == 1) c->right.deadzone = (float)atof(b);
    if ((p = key_line(text, "outer_r=")) && sscanf(p, "%47s", b) == 1) c->right.outer = (float)atof(b);
    if ((p = key_line(text, "trig=")) && sscanf(p, "%47s", b) == 1) c->trigger_threshold = (float)atof(b);
    if ((p = key_line(text, "rumble=")) && sscanf(p, "%47s", b) == 1) c->rumble_intensity = (float)atof(b);
    if ((p = key_line(text, "rumble_on=")) && sscanf(p, "%47s", b) == 1) c->rumble_enabled = atoi(b) ? 1 : 0;
    if ((p = key_line(text, "bind="))) {
        const char *q = p;
        for (i = 0; i < PAD_COMMON_BTNS; i++) {
            int v = atoi(q);
            if (v < 0 || v >= PAD_SRC_COUNT) { i = -1; break; }
            c->bind[i] = (unsigned char)v;
            while (*q && *q != ',' && *q != '\n' && *q != '\r') q++;
            if (*q == ',') q++;
            else break;
        }
        (void)i;
    }
    /* clamp calibration to sane ranges so a bad file can never brick input */
    if (c->left.deadzone < 0.0f) c->left.deadzone = 0.0f;
    if (c->left.deadzone > 0.9f) c->left.deadzone = 0.9f;
    if (c->right.deadzone < 0.0f) c->right.deadzone = 0.0f;
    if (c->right.deadzone > 0.9f) c->right.deadzone = 0.9f;
    if (c->left.outer < 0.5f) c->left.outer = 0.5f;
    if (c->right.outer < 0.5f) c->right.outer = 0.5f;
    if (c->trigger_threshold < 0.0f) c->trigger_threshold = 0.0f;
    if (c->trigger_threshold > 1.0f) c->trigger_threshold = 1.0f;
    if (c->rumble_intensity < 0.0f) c->rumble_intensity = 0.0f;
    if (c->rumble_intensity > 1.0f) c->rumble_intensity = 1.0f;
    return 1;
}

/* ---- raw -> processed --------------------------------------------------- */

void pad_fallback_layout(const unsigned char *raw_btns, int n_raw_btns,
                         const unsigned char *raw_hats, int n_raw_hats,
                         unsigned char out_btn[PAD_COMMON_BTNS])
{
    /* The common DirectInput layout (EasySMX D-mode): raw buttons arrive in
     * Y,B,A,X,L1,R1,L2,R2,Back,Start,L3,R3 order; the hat is the d-pad. */
    static const int map[12] = {
        5 /*Y*/, 6 /*B*/, 7 /*A*/, 8 /*X*/, 9 /*L1*/, 11 /*R1*/,
        10 /*L2*/, 12 /*R2*/, 13 /*Back*/, 14 /*Start*/, 16 /*L3*/, 17 /*R3*/
    };
    int i;
    memset(out_btn, 0, PAD_COMMON_BTNS);
    for (i = 0; i < 12 && i < n_raw_btns; i++)
        if (raw_btns[i]) out_btn[map[i]] = 1;
    if (n_raw_hats > 0) {
        unsigned char h = raw_hats[0];
        if (h & 1) out_btn[1] = 1;   /* up */
        if (h & 2) out_btn[2] = 1;   /* right */
        if (h & 4) out_btn[3] = 1;   /* down */
        if (h & 8) out_btn[4] = 1;   /* left */
    }
}

void pad_apply_stick(float *x, float *y, const PadStickCal *cal)
{
    float dx, dy, m, dead, outer, k;
    if (!x || !y || !cal) return;
    dx = *x; dy = *y;
    m = sqrtf(dx * dx + dy * dy);
    dead = cal->deadzone;
    outer = cal->outer > dead + 0.01f ? cal->outer : dead + 0.01f;
    if (m < dead || m <= 0.0f) { *x = 0.0f; *y = 0.0f; return; }
    k = (m - dead) / (outer - dead);
    if (k > 1.0f) k = 1.0f;
    k /= m;
    *x = dx * k;
    *y = dy * k;
}

void pad_process(const PadRawState *raw, const PadConfig *cfg, PadProcessed *out)
{
    unsigned char phys[PAD_COMMON_BTNS];
    PadConfig def;
    float lt, rt;
    int i;

    if (!out) return;
    memset(out, 0, sizeof *out);
    if (!raw || !raw->present) return;
    if (!cfg) { pad_config_default(&def); cfg = &def; }

    out->present = 1;
    out->mapped = raw->mapped;
    out->n_raw_axes = raw->n_axes > 16 ? 16 : raw->n_axes;
    for (i = 0; i < out->n_raw_axes; i++) out->raw_axes[i] = raw->axes[i];
    out->n_raw_btns = raw->n_btns > 32 ? 32 : raw->n_btns;
    for (i = 0; i < out->n_raw_btns; i++) out->raw_btns[i] = raw->btns[i];
    out->n_raw_hats = raw->n_hats > 4 ? 4 : raw->n_hats;
    for (i = 0; i < out->n_raw_hats; i++) out->raw_hats[i] = raw->hats[i];

    /* physical buttons in raylib-enum order */
    if (raw->mapped) {
        memset(phys, 0, sizeof phys);
        for (i = 1; i < PAD_COMMON_BTNS && i < raw->n_btns; i++) phys[i] = raw->btns[i] ? 1 : 0;
    } else {
        pad_fallback_layout(raw->btns, raw->n_btns, raw->hats, raw->n_hats, phys);
    }

    /* triggers: axis presses feed the physical L2/R2 slots at the calibrated
     * threshold (0.5 = today's behaviour), digital triggers already did. */
    lt = raw->n_axes > 4 ? raw->axes[4] : -1.0f;
    rt = raw->n_axes > 5 ? raw->axes[5] : -1.0f;
    if (lt > cfg->trigger_threshold) phys[10] = 1;
    if (rt > cfg->trigger_threshold) phys[12] = 1;

    /* sticks through the calibrated deadzone / outer zone */
    out->axis[0] = raw->n_axes > 0 ? raw->axes[0] : 0.0f;
    out->axis[1] = raw->n_axes > 1 ? raw->axes[1] : 0.0f;
    out->axis[2] = raw->n_axes > 2 ? raw->axes[2] : 0.0f;
    out->axis[3] = raw->n_axes > 3 ? raw->axes[3] : 0.0f;
    pad_apply_stick(&out->axis[0], &out->axis[1], &cfg->left);
    pad_apply_stick(&out->axis[2], &out->axis[3], &cfg->right);
    out->axis[4] = lt;
    out->axis[5] = rt;

    /* remap translation: virtual slot v <- configured source */
    for (i = 0; i < PAD_COMMON_BTNS; i++) {
        unsigned char src = cfg->bind[i];
        if (src < PAD_COMMON_BTNS) out->btn[i] = phys[src];
        else if (src == PAD_SRC_LT_AXIS) out->btn[i] = (unsigned char)(lt > cfg->trigger_threshold);
        else if (src == PAD_SRC_RT_AXIS) out->btn[i] = (unsigned char)(rt > cfg->trigger_threshold);
    }
}

/* ---- haptics ------------------------------------------------------------ */

static const PadHapticSpec kHaptic[PAD_HAPTIC_EVENT_COUNT] = {
    /* strong weak duration seconds */
    { 0.55f, 0.25f, 0.16f },  /* KICK_STRIKE (scaled by power) */
    { 0.25f, 0.45f, 0.22f },  /* MISTIMED_JUMP */
    { 0.35f, 0.50f, 0.25f },  /* SPILLED_CATCH */
    { 0.60f, 0.30f, 0.12f },  /* SHOULDER */
    { 0.70f, 0.35f, 0.14f },  /* TACKLE */
    { 0.50f, 0.20f, 0.18f },  /* TACKLED */
    { 0.90f, 0.60f, 0.50f },  /* GOAL */
    { 0.50f, 0.30f, 0.25f },  /* POINT */
    { 0.20f, 0.50f, 0.12f },  /* WHISTLE */
    { 0.15f, 0.15f, 0.08f },  /* LOW_STAMINA */
};

static const char *kHapticName[PAD_HAPTIC_EVENT_COUNT] = {
    "Kick strike", "Mistimed jump", "Spilled catch", "Shoulder contact",
    "Tackle", "Tackled", "Goal", "Point", "Whistle", "Low stamina",
};

const char *pad_haptic_event_name(PadHapticEvent e)
{
    if (e < 0 || e >= PAD_HAPTIC_EVENT_COUNT) return "?";
    return kHapticName[e];
}

const PadHapticSpec *pad_haptic_spec(PadHapticEvent e)
{
    if (e < 0 || e >= PAD_HAPTIC_EVENT_COUNT) return NULL;
    return &kHaptic[e];
}

static PadHapticBackend g_haptic_fn = NULL;
static void *g_haptic_ctx = NULL;

void pad_haptic_set_backend(PadHapticBackend fn, void *ctx)
{
    g_haptic_fn = fn;
    g_haptic_ctx = ctx;
}

void pad_haptic_play(const PadConfig *cfg, int slot, PadHapticEvent event, float scale)
{
    const PadHapticSpec *s;
    float k;
    PadConfig def;
    if (!cfg) { pad_config_default(&def); cfg = &def; }
    if (!cfg->rumble_enabled || cfg->rumble_intensity <= 0.0f) return;
    if (!g_haptic_fn) return;                    /* degrade silently */
    s = pad_haptic_spec(event);
    if (!s) return;
    if (scale < 0.0f) scale = 0.0f;
    if (scale > 1.0f) scale = 1.0f;
    k = cfg->rumble_intensity * scale;
    g_haptic_fn(g_haptic_ctx, slot, s->strong * k, s->weak * k, s->duration);
}

/* ---- per-GUID profile store -------------------------------------------- */

void pad_profiles_init(PadProfileStore *s)
{
    if (s) memset(s, 0, sizeof *s);
}

const PadConfig *pad_profiles_get(const PadProfileStore *s, const char *guid)
{
    int i;
    if (!s || !guid || !guid[0]) return NULL;
    for (i = 0; i < s->count; i++)
        if (strcmp(s->profile[i].guid, guid) == 0) return &s->profile[i];
    return NULL;
}

int pad_profiles_put(PadProfileStore *s, const PadConfig *cfg)
{
    int i;
    if (!s || !cfg) return -1;
    for (i = 0; i < s->count; i++)
        if (strcmp(s->profile[i].guid, cfg->guid) == 0) { s->profile[i] = *cfg; return i; }
    if (s->count >= PAD_MAX_PROFILES) return -1;
    s->profile[s->count] = *cfg;
    return s->count++;
}

int pad_profiles_save_text(const PadProfileStore *s, char *buf, size_t cap)
{
    size_t pos = 0;
    int i, n;
    if (!s || !buf || cap == 0) return 0;
    n = snprintf(buf, cap, "pad_profiles_v1=1\n");
    if (n < 0 || (size_t)n >= cap) { buf[cap - 1] = '\0'; return (int)cap - 1; }
    pos = (size_t)n;
    for (i = 0; i < s->count; i++) {
        char one[512];
        int len = pad_config_save_text(&s->profile[i], one, sizeof one);
        if (len <= 0) continue;
        n = snprintf(buf + pos, cap - pos, "%s", one);
        if (n < 0 || (size_t)n >= cap - pos) { buf[cap - 1] = '\0'; return (int)cap - 1; }
        pos += (size_t)n;
    }
    return (int)pos;
}

int pad_profiles_load_text(PadProfileStore *s, const char *text)
{
    const char *p, *next;
    if (!s) return 0;
    pad_profiles_init(s);
    if (!text) return 1;
    /* one block per "pad_cfg_v1=" header */
    p = strstr(text, "pad_cfg_v1=");
    while (p && s->count < PAD_MAX_PROFILES) {
        PadConfig c;
        next = strstr(p + 1, "pad_cfg_v1=");
        {
            char one[512];
            size_t len = next ? (size_t)(next - p) : strlen(p);
            if (len >= sizeof one) len = sizeof one - 1;
            memcpy(one, p, len);
            one[len] = '\0';
            if (pad_config_load_text(&c, one)) pad_profiles_put(s, &c);
        }
        p = next;
    }
    return 1;
}
