/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#include <Server/ParseConvert.h>
#include <Server/Server.h>
#include <Util/Checks/PlayerChecks.h>
#include <Util/Notice.h>
#include <uthash/uthash.h>

/* /pm #id <text> */
void cmd_pm(void* p_server, command_args_t arguments)
{
    server_t* server  = (server_t*) p_server;
    uint8_t   id      = 0;
    char*     rest    = NULL;
    int       well_formed = arguments.argc == 2 && parse_player(arguments.argv[1], &id, &rest) && rest[0] == ' ' &&
                      rest[1] != '\0';

    if (!well_formed) {
        send_server_notice(arguments.player, arguments.console, "No ID or invalid message");
        return;
    }
    const char* text   = rest + 1;
    player_t*   target = NULL;
    HASH_FIND(hh, server->players, &id, sizeof(uint8_t), target);
    if (target == NULL) {
        send_server_notice(arguments.player, arguments.console, "ID not in range or player doesnt exist");
        return;
    }
    if (!is_past_join_screen(target)) {
        return;
    }
    if (arguments.console) {
        send_server_notice(target, 0, "PM from Console: %s", text);
    } else {
        send_server_notice(target, 0, "PM from %s: %s", arguments.player->name, text);
    }
    send_server_notice(arguments.player, arguments.console, "PM sent to %s", target->name);
}
