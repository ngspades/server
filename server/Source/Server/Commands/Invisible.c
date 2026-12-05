/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#include <Server/Packets/Packets.h>
#include <Server/Server.h>
#include <Util/Checks/PlayerChecks.h>
#include <Util/Log.h>
#include <Util/Notice.h>

/* /inv: toggles the staff member's invisibility */
void cmd_inv(void* p_server, command_args_t arguments)
{
    server_t* server = (server_t*) p_server;
    player_t* player = arguments.player;

    if (arguments.console) {
        LOG_INFO("You cannot use this command from console");
        return;
    }
    if (player->is_invisible == 1) {
        player->is_invisible  = 0;
        player->allow_killing = 1;
        send_server_notice(player, arguments.console, "You are no longer invisible");
    } else if (player->is_invisible == 0) {
        player->is_invisible  = 1;
        player->allow_killing = 0;
        send_kill_action_packet(server, player, player, 0, 0, 1);
        send_server_notice(player, arguments.console, "You are now invisible");
    }
}
