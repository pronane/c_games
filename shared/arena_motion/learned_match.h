#ifndef LEARNED_MATCH_H
#define LEARNED_MATCH_H

/* Learned transition cost over AMRow features (#831).
 *
 * A small learned metric (lower-triangular Q15 factor L) replaces or
 * re-ranks the hand-tuned weighted L2 of am_search. Everything in the score
 * path is integer arithmetic on quantized inputs, so results are bit-stable
 * across platforms and optimisation levels. The model file is plain C
 * loadable ("AML1" little-endian) and carries training provenance; a model
 * whose training_licence field does not start with "CLEARED:" is refused,
 * and an absent or refused model falls back to database matching.
 *
 * Modes:
 *   AM_MATCH_DATABASE - exactly am_search_if behaviour (regression parity);
 *   AM_MATCH_LEARNED  - same hard filters/predicate, ranked by learned cost;
 *   AM_MATCH_HYBRID   - database top-K (8) then learned re-rank.
 * Ties always resolve to the earliest inserted row, like am_search_if.
 */
#include "arena_motion.h"

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

#define ALM_MAGIC 0x314D4C41u   /* "AML1" little-endian */
#define ALM_VERSION 1
#define ALM_DIMS AM_DIMENSIONS
#define ALM_HYBRID_TOP_K 8

typedef struct {
    int valid;                          /* 1 after a successful am_match_load */
    int32_t L[ALM_DIMS * ALM_DIMS];     /* Q15 lower-triangular metric factor */
    int32_t in_scale_q16[ALM_DIMS];     /* per-dim quantization: x -> x * scale (Q16) */
    char trainer[64];
    char training_data[256];
    char training_licence[128];         /* must start with "CLEARED:" to load */
    char created_utc[32];
    uint8_t weights_sha256[32];         /* record of the weights block, as trained */
} ALMModel;

typedef enum {
    AM_MATCH_DATABASE = 0,
    AM_MATCH_LEARNED = 1,
    AM_MATCH_HYBRID = 2
} AMMatchMode;

/* Load and validate a model (format + licence gate). Returns 1 on success,
 * 0 on any failure (missing file, bad magic/version/dims, refused licence).
 * The caller's model is left zeroed/invalid on failure. */
int am_match_load(const char *path, ALMModel *model);
/* Learned cost of one (query, row) pair, int64; LLONG_MAX-ish on bad input.
 * Exposed for tests and A/B tooling. */
int64_t am_match_cost(const ALMModel *model, const float query[ALM_DIMS],
                      const float row[ALM_DIMS]);
/* Mode switch. Setting LEARNED/HYBRID without a valid model is allowed:
 * searches then behave exactly like DATABASE (fallback contract). */
void am_match_set_mode(AMMatchMode mode);
AMMatchMode am_match_get_mode(void);
/* 1 when a valid model is loaded AND the mode will use it. */
int am_match_using_model(const ALMModel *model);
/* Mode-dispatched search: same return contract as am_search_if (index or -1).
 * DATABASE mode is byte-identical to am_search_if. model may be NULL. */
int am_search_ex(const ALMModel *model, AMMatchMode mode, const AMDatabase *db,
                 const AMQuery *query, AMRowPredicate predicate, void *context);

#ifdef __cplusplus
}
#endif

#endif /* LEARNED_MATCH_H */
