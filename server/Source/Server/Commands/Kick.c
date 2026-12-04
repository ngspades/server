/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#include <Server/ParseConvert.h>
#include <Server/Server.h>
#include <Util/Checks/PlayerChecks.h>
#include <Util/Notice.h>
#include <uthash/uthash.h>

/* /kick #id: disconnects a player */
void cmd_kick(void* p_server, command_args_t arguments)
{
    server_t* server = (server_t*) p_server;
    uint8_t   id     = 0;

    if (arguments.argc != 2 || !parse_player(arguments.argv[1], &id, NULL)) {
        send_server_notice(arguments.player,
                           arguments.console,
                           "You did not enter ID or entered incorrect argument");
        return;
    }
    player_t* target = NULL;
    HASH_FIND(hh, server->players, &id, sizeof(uint8_t), target);
    if (target == NULL) {
        send_server_notice(arguments.player, arguments.console, "ID not in range or player doesnt exist");
        return;
    }
    /* someone still on the join screen is left alone */
    if (is_past_join_screen(target)) {
        notice_kick(target, REASON_KICKED, CONN_CLOSE, "You were kicked by an admin");
        broadcast_server_notice(server, arguments.console, "Player %s (#%hhu) has been kicked", target->name, id);
    }
}
