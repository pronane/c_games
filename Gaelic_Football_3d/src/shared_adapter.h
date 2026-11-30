#ifndef GAELIC_SHARED_ADAPTER_H
#define GAELIC_SHARED_ADAPTER_H

#include "game.h"
#include "sports_sim_adapter.h"

/*
 * Adapter bridging Gaelic_Football_3d GameState and shared/sports_core contracts (#310).
 * GameState remains the single authoritative source of truth for GAA rules & possession;
 * snapshots exported to the renderer are strictly read-only.
 */
void gaelic_export_shared_snapshot(const GameState *game, SportsSimSnapshot *out);
SportsFieldContract gaelic_shared_field_contract(void);

#endif
