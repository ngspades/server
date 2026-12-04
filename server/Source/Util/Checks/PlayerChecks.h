/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#ifndef PLAYERCHECKS_H
#define PLAYERCHECKS_H

#include <Server/Structs/PlayerStruct.h>

/* Whether `player` gets network data about `player2` (name keeps its old
 * spelling). Spectators see everybody. */
uint8_t player_to_player_visibile(player_t* player, player_t* player2);
/* 1 once the player has left the join/map-loading phase. */
uint8_t is_past_join_screen(player_t* player);

#endif
