/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#include <Server/Server.h>
#include <Server/Staff.h>
#include <Util/Notice.h>

/* /admin <text>: a message for every staff member online */
void cmd_admin(void* p_server, command_args_t arguments)
{
    server_t* server = (server_t*) p_server;

    if (arguments.argc < 2) {
        send_server_notice(arguments.player, arguments.console, "Invalid message");
        return;
    }
    if (!arguments.console && arguments.player->admin_muted == 1) {
        send_server_notice(arguments.player,
                           arguments.console,
                           "You are not allowed to use this command (Admin muted)");
        return;
    }
    const char* sender = arguments.console ? "Console" : arguments.player->name;
    send_message_to_staff(server, "Staff from %s: %s", sender, arguments.argv[1]);
    send_server_notice(arguments.player, arguments.console, "Message sent to all staff members online");
}
