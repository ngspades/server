/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#ifndef BLOCKCHECKS_H
#define BLOCKCHECKS_H

#include <Server/Structs/CommandStruct.h>
#include <Server/Structs/ServerStruct.h>
#include <stdint.h>

/* Rate limit for block actions (build / destroy one / destroy three).
 * Returns 1 when allowed; staff are told when it is refused. */
uint8_t block_action_delay_check(
    server_t* server, player_t* player, uint64_t time_now, uint8_t action_type, uint8_t ignore_weapon);
/* A block may only be placed next to an existing solid block, above the water. */
uint8_t is_block_placable(server_t* server, vector3i_t pos);

#endif
