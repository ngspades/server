/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#pragma once

#include <Server/Structs/GamemodeStruct.h>
#include <Util/Types.h>

typedef struct protocol {
    uint8_t         num_users;
    uint8_t         num_team_users[256];
    uint8_t         num_players;
    uint8_t         max_players;
    color_t         color_fog;
    color_t         color_team[2];
    char            name_team[2][11];
    gamemode_t      current_gamemode;
    gamemode_vars_t gamemode;
    quad3d_t        spawns[2];
    uint32_t        input_flags;
} protocol_t;
