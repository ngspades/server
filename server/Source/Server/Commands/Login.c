/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#include <Server/Plugins.h>
#include <Server/Server.h>
#include <Util/Log.h>
#include <Util/Notice.h>
#include <ctype.h>
#include <string.h>

#define ROLE_COUNT(pl) (sizeof((pl)->role_list) / sizeof((pl)->role_list[0]))

static void lowercase_in_place(char* text)
{
    for (; *text != '\0'; text++) {
        *text = (char) tolower((unsigned char) *text);
    }
}

static const permissions_t* find_role(const player_t* player, const char* name)
{
    const permissions_t* hit = NULL;
    for (size_t n = 0; hit == NULL && n < ROLE_COUNT(player); n++) {
        if (!strcmp(player->role_list[n].access_level, name)) {
            hit = &player->role_list[n];
        }
    }
    return hit;
}

/* an empty configured password disables the role */
static int password_accepted(const permissions_t* role, const char* given)
{
    const char* wanted = *role->access_password;
    if (*wanted == '\0') {
        return 0;
    }
    return strcmp(given, wanted) == 0;
}

/* /login <role> <password> */
void cmd_login(void* p_server, command_args_t arguments)
{
    server_t* server = (server_t*) p_server;
    player_t* player = arguments.player;

    if (arguments.console) {
        LOG_INFO("You cannot use this command from console");
        return;
    }
    if (player->permissions != 0) {
        send_server_notice(player, arguments.console, "You are already logged in");
        return;
    }
    if (arguments.argc != 3) {
        send_server_notice(player, arguments.console, "Incorrect number of arguments to login");
        return;
    }
    lowercase_in_place(arguments.argv[1]);

    const permissions_t* role = find_role(player, arguments.argv[1]);
    if (role == NULL) {
        send_server_notice(player, arguments.console, "Invalid role");
        return;
    }
    if (!password_accepted(role, arguments.argv[2])) {
        send_server_notice(player, arguments.console, "Wrong password");
        return;
    }

    const uint32_t role_flag = (uint32_t) 1 << role->perm_level_offset;
    player->permissions |= role_flag;
    /* plugins may veto after the fact; a vetoing plugin informs the player itself */
    int allowed = plugins_on_login(server, player, role->access_level);
    if (allowed == 0) {
        player->permissions &= ~role_flag;
    } else {
        send_server_notice(player, arguments.console, "You logged in as %s", role->access_level);
    }
}

/* /logout */
void cmd_logout(void* p_server, command_args_t arguments)
{
    (void) p_server;
    if (!arguments.console) {
        arguments.player->permissions = 0;
        send_server_notice(arguments.player, arguments.console, "You logged out");
        return;
    }
    LOG_INFO("You cannot use this command from console");
}
