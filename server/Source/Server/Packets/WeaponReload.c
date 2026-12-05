/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */
#include <Server/GameApi.h>
#include <Server/Legacy/Wire075.h>
#include <Server/Packets/ReceivePackets.h>
#include <Server/Plugins.h>
#include <Server/Profile.h>
#include <Server/Proto10/Bridge.h>
#include <Server/Server.h>
#include <Util/Checks/PlayerChecks.h>
#include <Util/Log.h>
#include <Util/Nanos.h>

/* Mark the player as mid-reload and tell whoever needs to know, according to
 * the wire profile in use. */
static void _begin_reload(server_t* server, player_t* shooter)
{
    shooter->reloading                 = 1;
    shooter->timers.since_reload_start = get_nanos();

    if (!profile_is_075()) {
        proto10_bridge_reload(server, shooter);
    } else {
        legacy_send_weapon_reload(server, shooter, 1);
    }
    plugins_on_reload(server, shooter);
}

void game_player_reload(server_t* server, player_t* player)
{
    /* any reload request also releases both triggers */
    player->secondary_fire = 0;
    player->primary_fire   = 0;

    int can_reload = player->weapon_reserve != 0 && !player->reloading;
    if (can_reload) {
        _begin_reload(server, player);
    }
}

/* Only the leading id byte is consumed; whatever ammunition counts follow it
 * come from the client and are never looked at. */
void receive_weapon_reload(server_t* server, player_t* player, stream_t* data)
{
    uint8_t claimed_id = stream_read_u8(data);
    if (claimed_id != player->id) {
        LOG_WARNING("Player %s (#%hhu) sent a reload with id #%hhu", player->name, player->id, claimed_id);
    }
    game_player_reload(server, player);
}
