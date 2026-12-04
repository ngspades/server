/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#include <Server/Commands/Commands.h>
#include <Server/Packets/Packets.h>
#include <Server/ParseConvert.h>
#include <Server/Server.h>
#include <Util/Checks/PlayerChecks.h>
#include <Util/Log.h>
#include <Util/Notice.h>
#include <uthash/uthash.h>

/* permission level that lets someone kill other players */
enum { PERM_KILL_OTHERS = 30 };

static int killable(player_t* candidate)
{
    if (!is_past_join_screen(candidate)) {
        return 0;
    }
    return candidate->team != TEAM_SPECTATOR;
}

static void slay(server_t* server, player_t* victim)
{
    send_kill_action_packet(server, victim, victim, 0, 5, 0);
}

static int slay_everyone(server_t* server)
{
    int       slain = 0;
    player_t *cur, *nxt;
    HASH_ITER(hh, server->players, cur, nxt)
    {
        if (!killable(cur) || cur->hp <= 0) {
            continue;
        }
        slay(server, cur);
        slain++;
    }
    return slain;
}

/* /kill [all | #id ...]: yourself (anyone) or others (staff) */
void cmd_kill(void* p_server, command_args_t arguments)
{
    server_t* server = (server_t*) p_server;

    if (arguments.argc == 1) {
        if (arguments.console) {
            LOG_INFO("You cannot use this command without arguments from console");
        } else {
            slay(server, arguments.player);
        }
        return;
    }
    if (!player_has_permission(server, arguments.player, arguments.console, PERM_KILL_OTHERS)) {
        send_server_notice(arguments.player, arguments.console, "You have no permission to use this command.");
        return;
    }
    if (strcmp(arguments.argv[1], "all") == 0) {
        int total = slay_everyone(server);
        send_server_notice(arguments.player, arguments.console, "Killed %i players.", total);
        return;
    }

    uint32_t idx = 1;
    while (idx < arguments.argc) {
        const char* text = arguments.argv[idx++];
        uint8_t     pid  = 0;
        if (!parse_player((char*) text, &pid, NULL) || pid > server->protocol.max_players) {
            send_server_notice(arguments.player, arguments.console, "Invalid player \"%s\"!", text);
            return;
        }
        player_t* victim = NULL;
        HASH_FIND(hh, server->players, &pid, sizeof(uint8_t), victim);
        if (victim == NULL) {
            send_server_notice(arguments.player, arguments.console, "Player %hhu does not exist or is already dead", pid);
            return;
        }
        if (killable(victim)) {
            slay(server, victim);
            send_server_notice(arguments.player, arguments.console, "Killing player #%i...", (int) pid);
        }
    }
}
