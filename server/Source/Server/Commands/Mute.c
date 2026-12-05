/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#include <Server/ParseConvert.h>
#include <Server/Server.h>
#include <Util/Checks/PlayerChecks.h>
#include <Util/Notice.h>
#include <uthash/uthash.h>

/* The player a "/mute #id" style command names. Returns 0 after telling the
   caller what was wrong, or when the target is still joining (nothing to do);
   1 with *target set otherwise. */
static int resolve_target(server_t* server, command_args_t arguments, player_t** target)
{
    uint8_t id = 33;
    if (arguments.argc != 2 || !parse_player(arguments.argv[1], &id, NULL)) {
        send_server_notice(arguments.player,
                           arguments.console,
                           "You did not enter ID or entered incorrect argument");
        return 0;
    }
    player_t* found = NULL;
    HASH_FIND(hh, server->players, &id, sizeof(uint8_t), found);
    if (found == NULL) {
        send_server_notice(arguments.player, arguments.console, "ID not in range or player doesnt exist");
        return 0;
    }
    if (!is_past_join_screen(found)) {
        return 0;
    }
    *target = found;
    return 1;
}

/* /adminmute #id: allows or forbids a player to use /admin */
void cmd_admin_mute(void* p_server, command_args_t arguments)
{
    player_t* target;
    if (!resolve_target((server_t*) p_server, arguments, &target)) {
        return;
    }
    target->admin_muted = !target->admin_muted;
    send_server_notice(arguments.player,
                       arguments.console,
                       target->admin_muted ? "%s has been admin muted" : "%s has been admin unmuted",
                       target->name);
}

/* /mute #id: silences or frees a player's chat */
void cmd_mute(void* p_server, command_args_t arguments)
{
    server_t* server = (server_t*) p_server;
    player_t* target;
    if (!resolve_target(server, arguments, &target)) {
        return;
    }
    target->muted = !target->muted;
    broadcast_server_notice(server,
                            arguments.console,
                            target->muted ? "%s has been muted" : "%s has been unmuted",
                            target->name);
}
