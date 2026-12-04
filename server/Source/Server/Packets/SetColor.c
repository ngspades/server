/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */
#include <Server/GameApi.h>
#include <Server/Legacy/Wire075.h>
#include <Server/Packets/ReceivePackets.h>
#include <Server/Profile.h>
#include <Server/Server.h>
#include <Util/Log.h>

void game_player_set_color(server_t* server, player_t* player, color_t color)
{
    player->tool_color = color;
    if (profile_is_075()) {
        legacy_send_set_color(server, player, color);
    }
}

void receive_set_color(server_t* server, player_t* player, stream_t* data)
{
    uint8_t sender = stream_read_u8(data);
    color_t color  = stream_read_color_rgb(data);
    if (sender != player->id) {
        LOG_WARNING("Player %s (#%hhu) sent a colour with id #%hhu", player->name, player->id, sender);
    }
    game_player_set_color(server, player, color);
}
