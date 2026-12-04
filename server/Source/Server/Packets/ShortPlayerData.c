/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */
#include <Server/Packets/Packets.h>
#include <Server/Packets/ReceivePackets.h>
#include <Server/ParseConvert.h>
#include <Server/Player.h>
#include <Server/Server.h>
#include <Util/DataStream.h>
#include <Util/Enums.h>
#include <Util/Log.h>
#include <Util/Weapon.h>

/* Legacy join: only a team and a gun are sent. Name, plugin, game mode and
 * team counters are intentionally not involved. */
void receive_short_player(server_t* server, player_t* player, stream_t* data)
{
    if (player->team != TEAM_SPECTATOR) {
        return;
    }

    stream_skip(data, 1);
    uint8_t side = stream_read_u8(data);
    uint8_t gun  = stream_read_u8(data);

    const int known = side == TEAM_A || side == TEAM_B || side == TEAM_SPECTATOR;
    if (!known) {
        LOG_WARNING("Player %s (#%hhu) sent invalid team. Switching them to Spectator", player->name, player->id);
        side = TEAM_SPECTATOR;
    }

    player->weapon = gun;
    player->team   = side;
    set_default_player_ammo(player);
    player->state = STATE_SPAWNING;

    char address[64];
    char label[16];
    player_address(player, address, sizeof address);
    team_id_to_str(server, label, player->team);
    LOG_INFO("Player %s (%s, #%hhu) joined %s", player->name, address, player->id, label);
}
