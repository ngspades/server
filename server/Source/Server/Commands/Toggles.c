/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#include <Server/Gamemodes/Gamemode.h>
#include <Server/ParseConvert.h>
#include <Server/Server.h>
#include <Util/Checks/PlayerChecks.h>
#include <Util/Notice.h>
#include <strings.h>
#include <uthash/uthash.h>

/* A player named as "#id". Returns 0 when the text is no id at all; 1
   otherwise, with *player set (NULL when nobody has that id). */
static int named_player(server_t* server, const char* text, player_t** player)
{
    uint8_t id;
    if (!parse_player((char*) text, &id, NULL)) {
        return 0;
    }
    *player = NULL;
    HASH_FIND(hh, server->players, &id, sizeof(uint8_t), *player);
    return 1;
}

static void tell_missing(command_args_t arguments)
{
    send_server_notice(arguments.player, arguments.console, "ID not in range or player doesnt exist");
}

/* /tb [#id]: building for everyone, or for one player */
void cmd_toggle_build(void* p_server, command_args_t arguments)
{
    server_t* server = (server_t*) p_server;

    if (arguments.argc == 1) {
        server->global_ab = !server->global_ab;
        broadcast_server_notice(server,
                                arguments.console,
                                server->global_ab ? "Building has been enabled" : "Building has been disabled");
        return;
    }
    player_t* target;
    if (!named_player(server, arguments.argv[1], &target)) {
        return;
    }
    if (target == NULL) {
        tell_missing(arguments);
        return;
    }
    if (!is_past_join_screen(target)) {
        return;
    }
    target->can_build = !target->can_build;
    broadcast_server_notice(server,
                            arguments.console,
                            target->can_build ? "Building has been enabled for %s" : "Building has been disabled for %s",
                            target->name);
}

/* /tk [#id]: killing for everyone, or for one player */
void cmd_toggle_kill(void* p_server, command_args_t arguments)
{
    server_t* server = (server_t*) p_server;

    if (arguments.argc == 1) {
        server->global_ak = !server->global_ak;
        broadcast_server_notice(server,
                                arguments.console,
                                server->global_ak ? "Killing has been enabled" : "Killing has been disabled");
        return;
    }
    player_t* target;
    if (!named_player(server, arguments.argv[1], &target)) {
        return;
    }
    if (target == NULL) {
        tell_missing(arguments);
        return;
    }
    if (!is_past_join_screen(target)) {
        return;
    }
    target->allow_killing = !target->allow_killing;
    broadcast_server_notice(server,
                            arguments.console,
                            target->allow_killing ? "Killing has been enabled for %s" : "Killing has been disabled for %s",
                            target->name);
}

/* /ttk #id: team killing for one player */
void cmd_toggle_team_kill(void* p_server, command_args_t arguments)
{
    server_t* server = (server_t*) p_server;
    player_t* target;

    if (arguments.argc != 2 || !named_player(server, arguments.argv[1], &target)) {
        return;
    }
    if (target == NULL || !is_past_join_screen(target)) {
        tell_missing(arguments);
        return;
    }
    target->allow_team_killing = !target->allow_team_killing;
    broadcast_server_notice(server,
                            arguments.console,
                            target->allow_team_killing ? "Team killing has been enabled for %s"
                                                       : "Team killing has been disabled for %s",
                            target->name);
}

/* /classes [on|off] */
void cmd_classes(void* p_server, command_args_t arguments)
{
    server_t* server = (server_t*) p_server;
    int       on;

    if (arguments.argc == 1) {
        on = !gamemode_has(server, GM_FEAT_CLASSES);
    } else {
        const char* word = arguments.argv[1];
        if (strcasecmp(word, "on") == 0 || strcmp(word, "1") == 0 || strcasecmp(word, "yes") == 0) {
            on = 1;
        } else if (strcasecmp(word, "off") == 0 || strcmp(word, "0") == 0 || strcasecmp(word, "no") == 0) {
            on = 0;
        } else {
            send_server_notice(arguments.player, arguments.console, "Usage: classes [on|off]");
            return;
        }
    }
    if (!gamemode_set_classes(server, on)) {
        send_server_notice(arguments.player, arguments.console, "This mode has no classes option");
        return;
    }
    broadcast_server_notice(server, arguments.console, on ? "The classes are on" : "The classes are off");
}
