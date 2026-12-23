#include "ai_adapter.h"
#include "../../shared/sports_core/ai_intent.h"
#include "../../shared/gaa/gaa_common.h"
#include <string.h>
#include <math.h>

static const AiMlModel *gaAiModel;
static AiMlMode gaAiMode = AI_ML_MODE_RULE;

/* Diagnostic-only observer; omitted from normal game builds. */
#ifdef GA_AI_QUOTA_PROBE
void ga_quota_observe(const AiMlModel *, AiMlMode, const AiIntentConfig *,
                      const AiPlayerState *, int, int, const AiBallState *,
                      const AiIntent *);
#endif

void ga_ai_matcher(const AiMlModel *model, AiMlMode mode)
{
    gaAiModel = model;
    gaAiMode = mode;
}

#ifndef GAME_PITCH_LENGTH
#define GAME_PITCH_LENGTH 140.0f
#define GAME_PITCH_WIDTH 85.0f
#endif
#ifndef GAME_TEAM_SIZE
#define GAME_TEAM_SIZE 15
#endif

/* Legacy model feature mapping; positional semantics are under review (#959).
 * Do not change independently of the outcome collector and model evaluation. */
AiRole ga_ai_legacy_role(int idx) {
    if (idx == 0) return AI_ROLE_KEEPER;
    if (idx >= 1 && idx <= 3) return AI_ROLE_FORWARD;
    if (idx >= 12) return AI_ROLE_BACK;
    if (idx == 4 || idx == 5) return AI_ROLE_RUCK;
    return AI_ROLE_MID;
}

/* Corrected mapping for retraining (#959, gaa_role_map.h). Not yet active in
 * production — requires model + outcome-collector retrain and requalification.
 * Guarded by GAA_CORRECTED_ROLES; default remains legacy. */
#ifdef GAA_CORRECTED_ROLES
#include "../../shared/gaa/gaa_role_map.h"
AiRole ga_ai_corrected_role(int idx) { return gaa_corrected_role_gaelic(idx); }
#endif

static int ga_game_ai_from_intent(AiIntentKind k) {
    switch (k) {
    case AI_INTENT_CONTEST: return GAME_AI_CONTEST_LOOSE;
    case AI_INTENT_SHORT: return GAME_AI_SUPPORT_CLOSE;
    case AI_INTENT_OUTLET: return GAME_AI_SUPPORT_DEEP;
    case AI_INTENT_LEAD: return GAME_AI_SUPPORT_DEEP;
    case AI_INTENT_COVER: return GAME_AI_MARK_GOALSIDE;
    case AI_INTENT_MARK: return GAME_AI_MARK_GOALSIDE;
    case AI_INTENT_SHAPE: return GAME_AI_FORMATION;
    default: return GAME_AI_NONE;
    }
}

/* Local 3v3 guard — mirrors game_can_cross_half but without needing static access.
 * Only indices 1-3 (full-backs) and 12+ (full-forwards) are clamped by the law. */
static int ga_can_cross_half(const GameState *game, int team, int player, float target_x) {
    float half = GAME_PITCH_LENGTH * 0.5f;
    int i, count = 0;
    if (!game || !game->enforce_three_v_three) return 1;
    if (player >= 1 && player <= 3) {
        if (team == 0 ? target_x < half - 4.0f : target_x > half + 4.0f) return 1;
        for (i = 1; i < GAME_TEAM_SIZE; i++) {
            if (i == player || game->players[team][i].off) continue;
            if (team == 0 ? game->players[team][i].x < half - 1.0f
                          : game->players[team][i].x > half + 1.0f) count++;
        }
        return count >= 3;
    }
    if (player >= 12) {
        if (team == 0 ? target_x > half + 4.0f : target_x < half - 4.0f) return 1;
        for (i = 1; i < GAME_TEAM_SIZE; i++) {
            if (i == player || game->players[team][i].off) continue;
            if (team == 0 ? game->players[team][i].x > half + 1.0f
                          : game->players[team][i].x < half - 1.0f) count++;
        }
        return count >= 3;
    }
    return 1;
}

static float clampf_(float v, float lo, float hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

/* #918: tactical intent (rule, learned or hybrid) never takes the stick.
 * A human team owns its selected shirt and, while that team has the ball,
 * the carrier — even when selection has not yet moved onto them. CPU teams
 * keep every shirt, including the CPU-selected player and the CPU carrier.
 * The fields are read every tick, so a player switch, a turnover or the
 * restart ending hands the shirt to AI on the next step. Perception still
 * includes the human shirts; only the movement write is skipped. */
static int ga_human_owned(const GameState *game, int team, int idx) {
    if (!game->human_team[team]) return 0;
    if (team == 0 && idx == game->selected_player) return 1;
    if (idx == game->team_selected[team]) return 1;
    if (game->ball_team == team && game->ball_player == idx) return 1;
    return 0;
}

int ga_ai_update_shared(GameState *game, const int *chasers, float delta_time) {
    AiPlayerState all[AI_MAX_PLAYERS];
    AiBallState ball;
    AiIntentConfig cfg;
    AiIntent intents[AI_MAX_PLAYERS];
    int diag[AI_INTENT_COUNT] = {0};
    int n = 0, team, idx, assigned = 0;
#ifdef GA_AI_QUOTA_PROBE
    int home_count = 0;
#endif

    if (!game || !game->tactical_ai) return 0;
    if (delta_time < 0 || !isfinite(delta_time)) return 0;

    ai_intent_config_default(&cfg);
    cfg.contestQuota = 2;
    cfg.contestRadiusM = 5.0f;

    for (team = 0; team < 2; ++team) {
        for (idx = 0; idx < GAME_TEAM_SIZE; ++idx) {
            GamePlayer *p = &game->players[team][idx];
            if (n >= AI_MAX_PLAYERS) break;
            if (p->off) continue;
            all[n].pos.x = p->x;
            all[n].pos.z = p->z;
#ifdef GAA_CORRECTED_ROLES
            all[n].role = ga_ai_corrected_role(idx);
#else
            all[n].role = ga_ai_legacy_role(idx);
#endif
            all[n].stamina01 = clampf_(p->stamina, 0.0f, 1.0f);
            all[n].onField = 1;
            n++;
        }
#ifdef GA_AI_QUOTA_PROBE
        if (team == 0) home_count = n;
#endif
    }
    if (n == 0) return 0;

    ball.pos.x = game->ball.x;
    ball.pos.z = game->ball.z;
    ball.teamInPossession = game->ball_team;

    int onField = ai_team_intents_ex(gaAiModel, gaAiMode, &cfg, all, n, &ball, intents, diag);
    if (onField <= 0) return 0;
#ifdef GA_AI_QUOTA_PROBE
    ga_quota_observe(gaAiModel, gaAiMode, &cfg, all, n, home_count, &ball, intents);
#endif

    int flat = 0;
    for (team = 0; team < 2; ++team) {
        for (idx = 0; idx < GAME_TEAM_SIZE; ++idx) {
            GamePlayer *p = &game->players[team][idx];
            if (p->off) continue;
            if (flat >= n) break;
            if (ga_human_owned(game, team, idx)) {
                flat++;
                continue;
            }
            AiIntentKind kind = intents[flat].kind;

            /* #948 single-writer guard: same exclusions as ai_free/formation/cover.
             * Adapter must not duplicate chaser, pickup, busy, carrier or 3v3-cover writes. */
            if (chasers && chasers[team] == idx) { flat++; continue; }
            if (game_ai_handled(game, team, idx)) { flat++; continue; }
            if (game->pickup_team == team && game->pickup_player == idx) { flat++; continue; }
            if (game_player_is_busy(p)) { flat++; continue; }
            if (game->ball_team == team && game->ball_player == idx) { flat++; continue; }

            /* Respect legacy close/deep assignments (ai_support path) — do not overwrite tactical support lanes.
             * Adapter only fills SHAPE/COVER/MARK and any unassigned support where legacy left NONE.
             * This allows tactical_ai && ai_support coexistence without thrashing. */
            if (p->ai_intent == GAME_AI_SUPPORT_CLOSE || p->ai_intent == GAME_AI_SUPPORT_DEEP) {
                flat++;
                continue;
            }

            /* Only drive off-ball shape/cover/mark (and outlet/lead when tactical wants them).
             * Contest is handled by chaser/press logic; do not reassign here to avoid pack. */
            if (kind == AI_INTENT_SHORT || kind == AI_INTENT_OUTLET || kind == AI_INTENT_LEAD
                || kind == AI_INTENT_COVER || kind == AI_INTENT_SHAPE || kind == AI_INTENT_MARK) {

                float tx = intents[flat].target.x;
                float tz = intents[flat].target.z;

                /* The shared formation pack is not yet qualified for Gaelic's
                 * pitch coordinates, flattened teams or legacy role mapping
                 * (#969, #959). Preserve the previously qualified raw targets
                 * before applying the sport-specific formation below. */
                if (kind == AI_INTENT_LEAD) tx = p->x + 8.0f;
                else if (kind == AI_INTENT_OUTLET) tz = ball.pos.z - 8.0f;
                else if (kind == AI_INTENT_COVER) tx = p->x;

                /* Formation-biased refinement: blend naive shared target with real GAA shape
                 * so the portable layer respects sport-specific zones and spreads play.
                 * - SHAPE: use true formation home + ball drift (as update_formation does)
                 * - COVER/MARK: goalside offset already sensible; keep but nudge to formation corridor
                 * - LEAD/OUTLET/SHORT: pull toward formation width to avoid central clustering */
                float fx, fz;
                gaa_team_formation(team, idx, &fx, &fz);
                int possession = game->ball_team >= 0 ? game->ball_team : game->last_touch_team;
                float dir = team == 0 ? 1.0f : -1.0f;
                if (kind == AI_INTENT_SHAPE) {
                    tx = fx + (game->ball.x - GAME_PITCH_LENGTH * 0.5f) * 0.35f
                         + (possession == team ? 7.0f : -4.0f) * dir;
                    tz = fz + (game->ball.z - GAME_PITCH_WIDTH * 0.5f) * 0.25f;
                } else if (kind == AI_INTENT_LEAD) {
                    /* lead into space: push toward attacking goal along formation width */
                    float attackGoal = team == 0 ? GAME_PITCH_LENGTH : 0.0f;
                    float forwardX = clampf_(fx + dir * 18.0f, 10.0f, GAME_PITCH_LENGTH - 10.0f);
                    /* bias x toward goal, keep z from formation seam */
                    tx = tx * 0.45f + forwardX * 0.35f + (attackGoal + fx) * 0.10f;
                    tz = tz * 0.55f + fz * 0.45f;
                } else if (kind == AI_INTENT_OUTLET || kind == AI_INTENT_SHORT) {
                    tz = tz * 0.60f + fz * 0.40f;
                } else if (kind == AI_INTENT_COVER || kind == AI_INTENT_MARK) {
                    tz = tz * 0.80f + fz * 0.20f;
                }

                /* Enforce 3v3: never command a forward/back across half unless cover allows it */
                if (!ga_can_cross_half(game, team, idx, tx)) {
                    /* Redirect to formation-safe x on correct side of half */
                    float half = GAME_PITCH_LENGTH * 0.5f;
                    if (idx >= 1 && idx <= 3) {
                        tx = team == 0 ? half - 5.0f : half + 5.0f;
                    } else if (idx >= 12) {
                        tx = team == 0 ? half + 5.0f : half - 5.0f;
                    }
                }

                /* Clamp to pitch and apply same per-role x-clamps as ai_move_to */
                if (idx >= 1 && idx <= 3) tx = team == 0 ? fminf(tx, 66.0f) : fmaxf(tx, 74.0f);
                if (idx >= 12) tx = team == 0 ? fmaxf(tx, 74.0f) : fminf(tx, 66.0f);
                tx = clampf_(tx, 1.0f, GAME_PITCH_LENGTH - 1.0f);
                tz = clampf_(tz, 1.0f, GAME_PITCH_WIDTH - 1.0f);

                float dx = tx - p->x, dz = tz - p->z;
                float d = sqrtf(dx*dx + dz*dz);
                if (d > 0.8f) {
                    float speed = d > 5.0f ? 8.2f : 5.8f;
                    /* fatigue: low stamina jogs */
                    if (p->stamina < 0.40f) speed *= 0.82f + 0.18f * (p->stamina / 0.40f);
                    float step = fminf(game_arrive_speed(game, speed, d) * delta_time, d);
                    p->facing_x = dx / d; p->facing_z = dz / d;
                    p->x += p->facing_x * step;
                    p->z += p->facing_z * step;
                    p->movement = clampf_(step / (8.2f * delta_time), 0.0f, 1.0f);
                } else {
                    p->movement *= 0.5f;
                }
                p->ai_intent = ga_game_ai_from_intent(kind);
                tactical_observe_target(&p->tactical_observation, game->tactical_tick,
                                        tx, tz, -1, -1);
                tactical_observe_decision(&p->tactical_observation, game->tactical_tick,
                                          game_ai_intent_name((GameAiIntent)p->ai_intent),
                                          "shared tactical adapter", TACTICAL_OWNER_SHARED_AI);
                if (kind == AI_INTENT_MARK) {
                    /* AiIntent has no targetId: export the gap, never infer a mark. */
                    tactical_observe_assignment_unavailable(&p->tactical_observation);
                }
                /* Start one adapter-owned composite decision. Formation still
                 * evaluates its original waypoint in the original planner order
                 * on deferred state; one later commit publishes both waypoints. */
                game_mark_ai_handled(game, team, idx);
                assigned++;
            }
            flat++;
        }
    }
    (void)diag;
    return assigned;
}
