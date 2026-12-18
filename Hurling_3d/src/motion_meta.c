/*
 * motion_meta.c — #920 strict sidecar consumption for Hurling (see .h).
 *
 * Validation pipeline (each failure names the model and field in `diag`):
 *   1. sidecar file present next to the model          ("absent")
 *   2. shared strict reader accepts it                 ("malformed/schema/
 *       integrity/range" — motion_sidecar_load covers parse, required
 *       fields, finites, content hash and numeric ranges)
 *   3. sport identity is "hurling"                     ("sport")
 *   4. provenance matches the selected model GLB       ("provenance")
 *   5. every action row: name is a known game action   ("action")
 *   6. every action row: clip resolves in the game's
 *      clip-name table                                 ("clip")
 *   7. contact_frame is -1 exactly when contact is
 *      none — missing contact stays missing, never
 *      fabricated                                      ("contact")
 *   8. every contact/socket bone resolves to a known
 *      hurler-rig bone (canonical + alias names)       ("bone")
 * Values are built into a local copy and committed to `meta` only when the
 * whole sidecar passes — never partially populated.
 */
#include "motion_meta.h"
#include "motion_sidecar.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <math.h>

/* Game action vocabulary: the sidecar's action names (see
 * shared/arena_motion/motion_vocabulary.json + sport_maps/hurling.json; the
 * game also accepts its own "block" label for GAME_ACT_BLOCK). */
static const struct { const char *name; int act; } kActs[] = {
    { "kick", GAME_ACT_KICK }, { "free_kick", GAME_ACT_FREE_KICK },
    { "kickout", GAME_ACT_KICKOUT }, { "ground_kick", GAME_ACT_GROUND_KICK },
    { "handpass", GAME_ACT_HANDPASS }, { "solo", GAME_ACT_SOLO },
    { "pickup", GAME_ACT_PICKUP }, { "tackle", GAME_ACT_TACKLE },
    { "block", GAME_ACT_BLOCK },
    { "dive", GAME_ACT_DIVE }, { "catch", GAME_ACT_CATCH },
    { "hook", GAME_ACT_HOOK }, { "head_hit", GAME_ACT_HEAD_HIT },
    { "trip", GAME_ACT_TRIP }, { "fall", GAME_ACT_FALL },
};

/* Hurler-rig bone surface: canonical names the rig exposes (52 GE joints are
 * rig-local indexes; names are the shared vocabulary's landmarks) plus the
 * rig-native aliases some exports use. */
static const char *kCanonBones[] = {
    "pelvis", "head", "hand_l", "hand_r", "foot_l", "foot_r", "hurley",
    "ball_l", "ball_r",
};
static const struct { const char *alias; const char *canon; } kBoneAliases[] = {
    { "L_hand", "hand_l" }, { "R_hand", "hand_r" },
    { "L_foot", "foot_l" }, { "R_foot", "foot_r" },
    { "hip", "pelvis" }, { "torso", "pelvis" },
};

static const char *resolve_bone(const char *name)
{
    size_t i;
    for (i = 0; i < sizeof kBoneAliases / sizeof kBoneAliases[0]; i++)
        if (!strcmp(name, kBoneAliases[i].alias)) return kBoneAliases[i].canon;
    for (i = 0; i < sizeof kCanonBones / sizeof kCanonBones[0]; i++)
        if (!strcmp(name, kCanonBones[i])) return name;
    return NULL;
}

static void set_diag(char *diag, size_t n, const char *model, const char *fmt, ...)
{
    va_list ap;
    char why[192];
    if (!diag || !n) return;
    va_start(ap, fmt);
    vsnprintf(why, sizeof why, fmt, ap);
    va_end(ap);
    snprintf(diag, n, "%s: %s", model ? model : "(no model)", why);
}

/* Phase probe for load() failures: name the failing class without parsing
 * any value into runtime state (diagnostics only). */
static void load_failure_diag(const char *path, char *diag, size_t n)
{
    FILE *f = fopen(path, "rb");
    char head[4096];
    size_t got = 0;
    if (f) { got = fread(head, 1, sizeof head - 1, f); fclose(f); }
    head[got] = 0;
    if (strstr(head, "\"sforge.motion_sidecar/2\""))
        set_diag(diag, n, path, "unsupported schema \"sforge.motion_sidecar/2\"");
    else if (strstr(head, "0000000000000000000000000000000000000000000000000000000000000000"))
        set_diag(diag, n, path, "content hash mismatch (zero digest)");
    else
        set_diag(diag, n, path, "invalid sidecar (malformed JSON, missing fields, "
                                "out-of-range values or content hash mismatch)");
}

static int act_from_name(const char *name)
{
    size_t k;
    for (k = 0; k < sizeof kActs / sizeof kActs[0]; k++)
        if (!strcmp(name, kActs[k].name)) return kActs[k].act;
    return -1;
}

int hurling_motion_meta_load_path(HurlingMotionMeta *meta, const char *sidecar_path,
                                  const char *glb_path,
                                  const char *const *clip_names, int n_clips,
                                  char *diag, size_t diag_sz)
{
    MotionSidecar ms;
    HurlingMotionMeta tmp;
    const char *base;
    int i, k;

    if (meta) memset(meta, 0, sizeof *meta);
    if (diag && diag_sz) diag[0] = 0;
    base = glb_path ? strrchr(glb_path, '/') : NULL;
    base = base ? base + 1 : (glb_path ? glb_path : "(no model)");

    if (!meta || !sidecar_path || !glb_path || !clip_names || n_clips <= 0) {
        set_diag(diag, diag_sz, base, "internal: bad arguments");
        return 0;
    }
    if (!motion_sidecar_load(sidecar_path, &ms)) {
        FILE *probe = fopen(sidecar_path, "rb");
        if (!probe) set_diag(diag, diag_sz, base, "sidecar absent: %s", sidecar_path);
        else { fclose(probe); load_failure_diag(sidecar_path, diag, diag_sz); }
        return 0;
    }
    if (strcmp(ms.sport, "hurling") != 0) {
        set_diag(diag, diag_sz, base, "sport field \"%s\" is not \"hurling\"", ms.sport);
        return 0;
    }
    if (!motion_sidecar_source_matches(&ms, glb_path)) {
        set_diag(diag, diag_sz, base,
                 "provenance mismatch (source_glb %s / source_sha256 does not match %s)",
                 ms.source_glb[0] ? ms.source_glb : "(missing)", base);
        return 0;
    }
    /* simulation owns the ball: the sidecar's radius must match the game's */
    if (fabsf(ms.ball_radius - (float)GAME_BALL_REST) > 0.0001f) {
        set_diag(diag, diag_sz, base,
                 "ball.radius_m %.4f does not match the game ball %.4f",
                 (double)ms.ball_radius, (double)GAME_BALL_REST);
        return 0;
    }
    /* the hurler rig has no finger joints: finger data means wrong rig */
    if (ms.has_fingers) {
        set_diag(diag, diag_sz, base, "rig.fingers_indexes present but the hurler rig has no finger joints");
        return 0;
    }

    memset(&tmp, 0, sizeof tmp);
    tmp.ball_radius = ms.ball_radius;
    tmp.ball_clearance = ms.ball_clearance;
    tmp.has_stride = ms.has_stride;
    tmp.stride_scale_max = ms.stride_scale_max;
    tmp.stride_speed_min = ms.stride_speed_min;
    tmp.stride_speed_ref = ms.stride_speed_ref;
    for (i = 0; i < GAME_ACT_COUNT; i++) {
        tmp.contact_s[i] = -1.0f;
        tmp.contact_frame[i] = -1;
    }

    /* sockets: every bone must resolve to the rig (canonical or alias) */
    for (k = 0; k < ms.n_sockets; k++) {
        if (!resolve_bone(ms.socket_bone[k])) {
            set_diag(diag, diag_sz, base, "socket \"%s\" bone \"%s\" is not a hurler-rig bone",
                     ms.socket_name[k], ms.socket_bone[k]);
            return 0;
        }
    }

    for (i = 0; i < ms.n_actions; i++) {
        int act = act_from_name(ms.action_name[i]);
        int clip = -1;
        int frame = ms.action_contact_frame[i];
        int kind = ms.action_contact[i];
        if (act < 0) {
            set_diag(diag, diag_sz, base, "action \"%s\" is not a known game action",
                     ms.action_name[i]);
            return 0;
        }
        for (k = 0; k < n_clips; k++)
            if (!strcmp(ms.action_clip[i], clip_names[k])) { clip = k; break; }
        if (clip < 0) {
            set_diag(diag, diag_sz, base, "action \"%s\" clip \"%s\" is not a game clip",
                     ms.action_name[i], ms.action_clip[i]);
            return 0;
        }
        /* missing contact stays missing: frame -1 exactly when kind is none */
        if ((frame < 0) != (kind == 0)) {
            set_diag(diag, diag_sz, base,
                     "action \"%s\" contact_frame %d inconsistent with contact kind %d "
                     "(-1 exactly when none)", ms.action_name[i], frame, kind);
            return 0;
        }
        if (frame >= 0 && ms.action_contact_time[i] < 0.0f) {
            set_diag(diag, diag_sz, base,
                     "action \"%s\" contact_frame %d without contact_time_s",
                     ms.action_name[i], frame);
            return 0;
        }
        if (ms.action_contact_bone[i][0] && !resolve_bone(ms.action_contact_bone[i])) {
            set_diag(diag, diag_sz, base, "action \"%s\" contact bone \"%s\" is not a hurler-rig bone",
                     ms.action_name[i], ms.action_contact_bone[i]);
            return 0;
        }
        tmp.has_row[act] = 1;
        tmp.clip[act] = clip;
        tmp.start[act] = ms.action_start[i];
        tmp.end[act] = ms.action_end[i];
        tmp.rate[act] = ms.action_rate[i];
        tmp.contact[act] = kind;
        tmp.contact_frame[act] = frame;
        if (ms.action_contact_bone[i][0])
            snprintf(tmp.contact_bone[act], sizeof tmp.contact_bone[act], "%s", ms.action_contact_bone[i]);
        tmp.contact_s[act] = ms.action_contact_time[i];
        tmp.applied++;
    }

    tmp.valid = 1;
    tmp.raw = ms;                     /* raw rows for authored-contact lookup */
    *meta = tmp;                      /* atomic commit */
    return 1;
}

int hurling_motion_meta_load(HurlingMotionMeta *meta, const char *glb_path,
                             const char *const *clip_names, int n_clips,
                             char *diag, size_t diag_sz)
{
    char path[1024];
    char *dot;
    if (!glb_path) {
        if (meta) memset(meta, 0, sizeof *meta);
        set_diag(diag, diag_sz, NULL, "sidecar absent: no model given");
        return 0;
    }
    snprintf(path, sizeof path, "%s", glb_path);
    dot = strrchr(path, '.');
    if (dot && !strchr(dot, '/')) *dot = 0;
    strncat(path, ".motion.json", sizeof path - strlen(path) - 1);
    return hurling_motion_meta_load_path(meta, path, glb_path, clip_names, n_clips,
                                         diag, diag_sz);
}
