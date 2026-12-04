/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */
#include <Server/Events.h>
#include <Server/Legacy/Wire075.h>
#include <Server/ParseConvert.h>
#include <Server/Player.h>
#include <Server/Profile.h>
#include <Server/Proto10/Bridge.h>
#include <Server/Server.h>
#include <Util/Log.h>

/* The caller frees the player and fixes the counters. */
void send_player_left(server_t* server, player_t* player)
{
    char ip[64];
    player_address(player, ip, sizeof ip);
    LOG_INFO("Player %s (%s, #%hhu) disconnected", player->name, ip, player->id);

    on_player_disconnect_run(server, player);

    /* removes the body from 1.0 clients; bots would otherwise stay as ghosts */
    proto10_bridge_player_left(server, player);

    if (profile_is_075()) {
        legacy_send_player_left(server, player);
    }
}
