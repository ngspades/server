/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#ifndef WEAPONCHECKS_H
#define WEAPONCHECKS_H

#include <Server/Structs/CommandStruct.h>
#include <Server/Structs/ServerStruct.h>
#include <stdint.h>

/* Checks a gun shot that destroys a block (0.75: one packet per destroyed
 * block). Returns 1 when allowed, 0 when refused. */
uint8_t block_action_weapon_checks(server_t* server, player_t* player, uint64_t time_now);
/* Variant for protocol 1.0, where every shot that meets a block is sent: the
 * gun's rate is enforced on average, with slack for network jitter. */
uint8_t block_action_weapon_checks_paced(server_t* server, player_t* player, uint64_t time_now);

#endif
