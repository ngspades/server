/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#include <Util/Checks/PlayerChecks.h>
#include <Util/Enums.h>
#include <math.h>

/* Horizontal radius, in blocks, inside which players are relevant to each other. */
#define VISIBILITY_RADIUS 132

uint8_t player_to_player_visibile(player_t* player, player_t* player2)
{
    float dx   = player->movement.position.x - player2->movement.position.x;
    float dy   = player->movement.position.y - player2->movement.position.y;
    float dist = sqrtf(dx * dx + dy * dy);

    if (player->team == TEAM_SPECTATOR) {
        return 1;
    }
    return dist < VISIBILITY_RADIUS ? 1 : 0;
}

uint8_t is_past_join_screen(player_t* player)
{
    switch (player->state) {
        case STATE_SPAWNING:
        case STATE_WAITING_FOR_RESPAWN:
        case STATE_READY:
            return 1;
        default:
            return 0;
    }
}
