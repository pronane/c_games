/* ai_acceptance.h - #831 per-sport tactical-model acceptance registry.
 *
 * models/acceptance.json records the owner's gate decision per sport (which
 * model, if any, is accepted and in which modes). This module parses that
 * fixed schema with no dependencies. Queries fail closed: with no registry
 * loaded (or for an unknown sport) no model is accepted and no ML mode is
 * allowed, so callers fall back to rule - the shipped default.
 */
#ifndef AI_ACCEPTANCE_H
#define AI_ACCEPTANCE_H

#ifdef __cplusplus
extern "C" {
#endif

/* Load the registry (JSON, fixed schema). Returns 1 on success. */
int ai_acceptance_load(const char *path);

/* Model file name accepted for the sport (e.g. "tactical_outcome_v1.aai"),
 * or NULL when none is accepted (rejected / unknown sport / not loaded). */
const char *ai_acceptance_model(const char *sport);

/* 1 when the AI mode (AiMlMode: 0 rule, 1 learned, 2 hybrid) is allowed for
 * the sport WITHOUT an explicit model override. Rule is always allowed. */
int ai_acceptance_mode_ok(const char *sport, int ai_ml_mode);

/* Decision string for logging: "accept", "accept-conservative", "reject",
 * or NULL for an unknown sport. */
const char *ai_acceptance_decision(const char *sport);

#ifdef __cplusplus
}
#endif
#endif /* AI_ACCEPTANCE_H */
