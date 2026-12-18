/*
 * motion_meta.h — #920 strict Sprite Forge motion sidecar consumption (Hurling).
 *
 * Resolves `<model>.motion.json` adjacent to the selected model, validates it
 * with the shared strict reader (shared/gaa/motion_sidecar.c) plus Hurling's
 * rig/vocabulary gates, and applies the validated values ATOMICALLY: either
 * the whole sidecar is applied or none of it is (the caller keeps its
 * compiled-in fallback).
 *
 * Value precedence (see docs/sidecar/HURLING_SIDECAR.md):
 *     legacy .grip override  >  motion sidecar  >  compiled-in tables
 * Hurling ships no .grip files today; the policy exists so any future legacy
 * override keeps Gaelic's documented " .grip still overrides " rule.
 *
 * Diagnostics: on rejection `diag` names the model and the failing field so
 * the caller can log once per load and fall back without crashing.
 */
#ifndef HURLING_MOTION_META_H
#define HURLING_MOTION_META_H

#include <stddef.h>
#include "game.h"
#include "motion_sidecar.h"

typedef struct {
    int valid;                 /* 1 = sidecar validated and applied          */
    int applied;               /* action rows applied                        */
    float ball_radius;         /* > 0 when the sidecar carried ball data     */
    float ball_clearance;
    int has_fingers;           /* hurler rig has none; sidecars with finger
                                * data are rejected (rig fact)               */
    int fingers[2][5][3];
    /* stride curve (presentation): absent when has_stride == 0 */
    int has_stride;
    float stride_scale_max;
    float stride_speed_min;
    float stride_speed_ref;
    /* per-game-action presentation overrides (ACTION_CLIPS surface) */
    int   has_row[GAME_ACT_COUNT];
    int   clip[GAME_ACT_COUNT];
    float start[GAME_ACT_COUNT];
    float end[GAME_ACT_COUNT];
    float rate[GAME_ACT_COUNT];
    int   contact[GAME_ACT_COUNT];      /* contact kind code 0..5            */
    int   contact_frame[GAME_ACT_COUNT];   /* -1 when none/unknown            */
    char  contact_bone[GAME_ACT_COUNT][24];
    float contact_s[GAME_ACT_COUNT];    /* contact time in clip s; <0 absent */
    /* the validated raw rows (authored contact lookup, e.g. detectContacts) */
    MotionSidecar raw;
} HurlingMotionMeta;

/* Derive `<glb-without-ext>.motion.json`, validate, apply. Returns meta->valid. */
int hurling_motion_meta_load(HurlingMotionMeta *meta, const char *glb_path,
                             const char *const *clip_names, int n_clips,
                             char *diag, size_t diag_sz);

/* Test/diagnostic entry: explicit sidecar path against a model GLB. */
int hurling_motion_meta_load_path(HurlingMotionMeta *meta, const char *sidecar_path,
                                  const char *glb_path,
                                  const char *const *clip_names, int n_clips,
                                  char *diag, size_t diag_sz);

#endif /* HURLING_MOTION_META_H */
