/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#include <Server/Server.h>
#include <Util/Checks/PlayerChecks.h>
#include <Util/Notice.h>
#include <uthash/uthash.h>

/* /say <text>: the text to everyone in the game, as the server */
void cmd_say(void* p_server, command_args_t arguments)
{
    server_t* server = (server_t*) p_server;

    if (arguments.argc != 2) {
        send_server_notice(arguments.player, arguments.console, "Invalid message");
        return;
    }
    player_t *player, *tmp;
    HASH_ITER(hh, server->players, player, tmp)
    {
        if (is_past_join_screen(player)) {
            /* the text is data, never the format */
            send_server_notice(player, 0, "%s", arguments.argv[1]);
        }
    }
}
