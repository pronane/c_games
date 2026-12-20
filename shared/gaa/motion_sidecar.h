/*
 * motion_sidecar.h — minimal stdio-only reader for <model>.motion.json
 *
 * The sidecar schema is documented in sprite_forge/MOTION_SIDECAR_SCHEMA.md
 * (issued by forge.py motion-sidecar). This reader is deliberately
 * dependency-free (stdio + libc) so any target — game, tool, test — can
 * consume the same generated numbers without linking a JSON library.
 *
 * Hurling + Gaelic profiles: stride_limit and fingers are optional (hurling
 * has no stride curve; the hurler rig has no finger joints). Sockets declare
 * bone attachments (helmet/hurley_grip/hurley/ball_carry). Contact kinds
 * include hurling's "hurley_bas" (peak hurley speed).
 */
#ifndef MOTION_SIDECAR_H
#define MOTION_SIDECAR_H

#ifdef __cplusplus
extern "C" {
#endif

#define MS_MAX_ACTIONS 64
#define MS_MAX_NAME 48
#define MS_MAX_SOCKETS 16

typedef struct {
    int valid;                    /* 1 when a sidecar parsed successfully    */
    char sport[16];               /* sport identity or provenance profile */
    char content_sha256[65];      /* producer digest of canonical payload */
    char source_glb[128];         /* provenance source basename */
    char source_sha256[65];       /* provenance hash of source GLB */
    /* stride-limit curve (presentation): absent when has_stride == 0 */
    int has_stride;
    float stride_scale_max;
    float stride_speed_min;
    float stride_speed_ref;
    float ball_radius;
    float ball_clearance;
    /* finger joint indices (GE joints), [0=left,1=right][group][segment]:
     * absent when has_fingers == 0 (rig without finger joints) */
    int has_fingers;
    int fingers[2][5][3];
    /* bone-attachment sockets (name -> bone) */
    int n_sockets;
    char socket_name[MS_MAX_SOCKETS][24];
    char socket_bone[MS_MAX_SOCKETS][24];
    /* action rows (the ACTION_CLIPS mirror) */
    int n_actions;
    char action_name[MS_MAX_ACTIONS][MS_MAX_NAME];
    char action_clip[MS_MAX_ACTIONS][MS_MAX_NAME];
    float action_start[MS_MAX_ACTIONS];
    float action_end[MS_MAX_ACTIONS];
    float action_rate[MS_MAX_ACTIONS];
    int action_contact[MS_MAX_ACTIONS];      /* 0 none 1 foot 2 hand 3 hand_reach 4 head_reach 5 hurley_bas */
    int action_contact_frame[MS_MAX_ACTIONS]; /* -1 when unknown */
    char action_contact_bone[MS_MAX_ACTIONS][24];
    /* contact time in clip seconds: -1 when unknown/none (additive #920) */
    float action_contact_time[MS_MAX_ACTIONS];
} MotionSidecar;

/* Load and parse `path` into *out. Returns 1 on success, 0 on any failure
 * (missing file, malformed JSON, missing required fields) — the caller keeps
 * its compiled-in fallback in that case. */
int motion_sidecar_load(const char *path, MotionSidecar *out);
/* Match provenance to the selected model file (basename and SHA-256). */
int motion_sidecar_source_matches(const MotionSidecar *sidecar, const char *glb_path);
/* SHA-256 canonical JSON with root content_sha256 omitted. */
int motion_sidecar_content_digest(const char *json, char out_hex[65]);

#ifdef __cplusplus
}
#endif

#endif /* MOTION_SIDECAR_H */
