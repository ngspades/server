/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#include <Server/Commands/Commands.h>
#include <Server/Plugins.h>
#include <Server/Server.h>
#include <Util/Notice.h>
#include <uthash/utlist.h>

/* /help: the commands the caller may use, then the plugins' */
void cmd_help(void* p_server, command_args_t arguments)
{
    server_t* server = (server_t*) p_server;
    const char* header = "Commands available to you:";

    /* a console reads top to bottom, a game chat shows the newest line last:
       the header goes first for one and last for the other */
    if (arguments.console) {
        send_server_notice(arguments.player, arguments.console, "%s", header);
    }
    command_t* cmd;
    LL_FOREACH(server->cmds_list, cmd)
    {
        if (cmd->permissions == 0 ||
            player_has_permission(server, arguments.player, arguments.console, cmd->permissions)) {
            send_server_notice(arguments.player,
                               arguments.console,
                               "[Command: %s, Description: %s]",
                               cmd->id,
                               cmd->description);
        }
    }
    plugins_help(server, arguments.player, arguments.console);
    if (!arguments.console) {
        send_server_notice(arguments.player, arguments.console, "%s", header);
    }
}
