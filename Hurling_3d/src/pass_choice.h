#ifndef HURLING_PASS_CHOICE_H
#define HURLING_PASS_CHOICE_H

#include "game.h"

/* Who a computer player gives it to, and whether he hands it or strikes it, learned from our own matches (#831).
 *
 * For every pass that is on, two small networks (one for hand passes, one for struck ones) say how many points better off his
 * side should be 20 seconds later. He takes the best. They were trained on passes picked at random in computer-v-computer
 * matches, with what then happened to the score. Plain C, no model file to load, and the same answer on every machine.
 *
 *   tools/pass_choice_lab.c collects the passes, and plays the learned side against the rules;
 *   tools/train_pass_choice.py writes pass_choice_weights.h. */
#define PASS_FEATURES 12
#define PASS_HIDDEN 24
#define PASS_BY_HAND 0
#define PASS_STRUCK 1

typedef struct PassOption {
    int player;
    float x, z, distance;
    float rule_score;                   /* what the rules think of it */
    float feature[PASS_FEATURES];
} PassOption;

/* Measuring tools only: looks at each choice, and may make another one. NULL in the game. */
typedef struct PassChoiceProbe {
    int (*pick)(const GameState *game, int team, int kind, const PassOption *options, int count, int chosen);
    void (*passed)(const GameState *game, int team, int kind, const PassOption *option);
} PassChoiceProbe;
extern const PassChoiceProbe *hurling_pass_probe;

/* Points better off 20 seconds after this pass. */
float hurling_pass_worth(int kind, const PassOption *option);

#endif
