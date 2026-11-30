#ifndef HURLING_SHARED_ADAPTER_H
#define HURLING_SHARED_ADAPTER_H

#include "game.h"
#include "sports_sim_adapter.h"

SportsFieldContract hurling_field_contract(void);
void hurling_export_shared_snapshot(const GameState *game, SportsSimSnapshot *out);

#endif
