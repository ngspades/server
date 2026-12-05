/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#include <Server/Server.h>
#include <Util/Notice.h>
#include <uthash/uthash.h>

/* tell the asker about one holder */
static void announce_holder(command_args_t arguments, const player_t* holder)
{
    send_server_notice(arguments.player,
                       arguments.console,
                       "Player %s (#%hhu) has intel",
                       holder->name,
                       holder->id);
}

/* /intel: list whoever is carrying the intel */
void cmd_intel(void* p_server, command_args_t arguments)
{
    server_t* server = (server_t*) p_server;
    player_t *entry, *next;
    unsigned  holders = 0;

    HASH_ITER(hh, server->players, entry, next)
    {
        if (entry->state == STATE_DISCONNECTED || !entry->has_intel) {
            continue;
        }
        announce_holder(arguments, entry);
        holders++;
    }
    if (holders > 0) {
        return;
    }

    /* nobody has it; a team that still believes otherwise gets reported */
    int stale_team = -1;
    for (int t = 0; t < 2 && stale_team < 0; ++t) {
        if (server->protocol.gamemode.intel_held[t]) {
            stale_team = t;
        }
    }
    if (stale_team >= 0) {
        send_server_notice(arguments.player,
                           arguments.console,
                           "Intel is not being held but intel of team %d thinks it is",
                           stale_team);
    }
    send_server_notice(arguments.player, arguments.console, "Intel is not being held");
}
