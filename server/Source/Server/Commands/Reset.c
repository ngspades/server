/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#include <Server/Server.h>
#include <uthash/uthash.h>

/* /reset: everyone reloads, and the match starts again */
void cmd_reset(void* p_server, command_args_t arguments)
{
    (void) arguments;
    server_t* server = (server_t*) p_server;
    player_t *player, *tmp;

    HASH_ITER(hh, server->players, player, tmp)
    {
        if (player->state != STATE_DISCONNECTED) {
            player->state = STATE_STARTING_MAP;
        }
    }
    server_reset(server);
}
