/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#include <Server/ParseConvert.h>
#include <Server/Server.h>
#include <Server/Structs/ServerStruct.h>
#include <Util/Checks/PlayerChecks.h>
#include <Util/Notice.h>
#include <stdio.h>

/* id used as the starting point when the console runs the command */
#define CONSOLE_START_ID 33

/* version handshake letter -> client product name */
static const char* client_name(char code)
{
    if (code == 'o') {
        return "OpenSpades";
    }
    return code == 'B' ? GAME_NAME : "Voxlap";
}

static player_t* find_visible(server_t* server, uint8_t wanted)
{
    player_t* found = NULL;
    if (wanted < server->protocol.max_players) {
        HASH_FIND(hh, server->players, &wanted, sizeof(uint8_t), found);
    }
    if (found != NULL && !is_past_join_screen(found)) {
        found = NULL;
    }
    return found;
}

/* /client and /clin [#id]: which client and version a player runs */
void cmd_clin(void* p_server, command_args_t arguments)
{
    server_t* server = (server_t*) p_server;
    uint8_t   wanted = arguments.console ? CONSOLE_START_ID : arguments.player->id;
    const int has_id = arguments.argc == 2;

    if (arguments.argc > 2) {
        send_server_notice(arguments.player, arguments.console, "Too many arguments");
        return;
    }
    if (arguments.console && !has_id) {
        send_server_notice(arguments.player, arguments.console, "No ID given");
        return;
    }
    if (has_id && !parse_player(arguments.argv[1], &wanted, NULL)) {
        send_server_notice(arguments.player, arguments.console, "Invalid ID. Wrong format");
        return;
    }

    const player_t* subject = find_visible(server, wanted);
    if (subject == NULL) {
        send_server_notice(arguments.player, arguments.console, "Invalid ID. Player doesnt exist");
        return;
    }
    send_server_notice(arguments.player,
                       arguments.console,
                       "Player %s is running %s version %d.%d.%d on %s",
                       subject->name,
                       client_name(subject->client),
                       subject->version_major,
                       subject->version_minor,
                       subject->version_revision,
                       subject->os_info);
}
