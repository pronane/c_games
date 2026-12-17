/* ai_acceptance_tests.c - #831 gate-decision registry pins.
 * The acceptance registry is the owner's decision on the 16-seed-family
 * evidence (PR #972): accept gaelic (learned+hybrid), reject hurling,
 * conservative-accept aussie (hybrid-only). Fail closed everywhere. */
#include "ai_acceptance.h"

#include <stdio.h>
#include <string.h>

static int fails;

static void check(int ok, const char *what)
{
    printf("%-5s %s\n", ok ? "ok" : "FAIL", what);
    if (!ok) ++fails;
}

int main(int argc, char **argv)
{
    const char *path = argc > 1 ? argv[1] : "../shared/sports_core/models/acceptance.json";
    check(ai_acceptance_load(path), "registry loads");

    /* per-sport decisions */
    check(ai_acceptance_decision("gaelic") && strcmp(ai_acceptance_decision("gaelic"), "accept") == 0,
          "gaelic: accept");
    check(ai_acceptance_model("gaelic") && strcmp(ai_acceptance_model("gaelic"), "tactical_outcome_v1.aai") == 0,
          "gaelic: accepted model is tactical_outcome_v1.aai");
    check(ai_acceptance_decision("hurling") && strcmp(ai_acceptance_decision("hurling"), "reject") == 0,
          "hurling: reject");
    check(ai_acceptance_model("hurling") == NULL, "hurling: no accepted model");
    check(ai_acceptance_decision("aussie") && strcmp(ai_acceptance_decision("aussie"), "accept-conservative") == 0,
          "aussie: accept-conservative");
    check(ai_acceptance_model("aussie") && strcmp(ai_acceptance_model("aussie"), "tactical_outcome_v1.aai") == 0,
          "aussie: accepted model is tactical_outcome_v1.aai");

    /* mode gates (0 rule, 1 learned, 2 hybrid) */
    check(ai_acceptance_mode_ok("gaelic", 0) && ai_acceptance_mode_ok("gaelic", 1) && ai_acceptance_mode_ok("gaelic", 2),
          "gaelic: rule + learned + hybrid allowed");
    check(ai_acceptance_mode_ok("hurling", 0) && !ai_acceptance_mode_ok("hurling", 1) && !ai_acceptance_mode_ok("hurling", 2),
          "hurling: rule only");
    check(ai_acceptance_mode_ok("aussie", 0) && !ai_acceptance_mode_ok("aussie", 1) && ai_acceptance_mode_ok("aussie", 2),
          "aussie: rule + hybrid only (conservative)");

    /* fail closed */
    check(!ai_acceptance_mode_ok("arena_fc", 1) && ai_acceptance_model("arena_fc") == NULL,
          "unknown sport: no model, no ML modes");
    check(!ai_acceptance_load("no/such/file.json") && ai_acceptance_model("gaelic") == NULL,
          "unloadable registry: queries fail closed");

    printf("%s\n", fails ? "FAILURES" : "all acceptance checks passed");
    return fails ? 1 : 0;
}
