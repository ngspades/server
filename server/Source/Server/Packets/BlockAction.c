/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */
#include <Server/Anticheat.h>
#include <Server/Block.h>
#include <Server/Bots.h>
#include <Server/Gamemodes/Gamemode.h>
#include <Server/GameApi.h>
#include <Server/Packets/ReceivePackets.h>
#include <Server/Server.h>
#include <Util/Checks/PositionChecks.h>
#include <Util/Enums.h>
#include <Util/Log.h>

/* Which action may each tool ask for? Spade digs (1 or 2), block builds (0),
 * and a gun may break one block. */
static int _tool_may(uint8_t tool, uint8_t action)
{
    switch (tool) {
        case TOOL_SPADE: return action == 1 || action == 2;
        case TOOL_BLOCK: return action == 0;
        case TOOL_GUN:   return action == 1;
        default:         return 0;
    }
}

static int _cell_solid(server_t* server, uint32_t x, uint32_t y, uint32_t z)
{
    vector3i_t c = {(int) x, (int) y, (int) z};
    return valid_pos_v3i(server, c) && map_solid(&server->s_map.map, x, y, z);
}

void game_player_block_action(server_t* server, player_t* player, uint8_t action_type, uint32_t X, uint32_t Y,
                              uint32_t Z)
{
    if (!player->can_build || !server->global_ab || player->sprinting) {
        return;
    }

    if (!_tool_may(player->item, action_type)) {
        anticheat_report(server, player, ANTICHEAT_BLOCK, 1, "item_action");
        LOG_WARNING("Player %s (#%hhu) may be using BlockExploit with item %d and action %d", player->name,
                    player->id, (int) player->item, (int) action_type);
        return;
    }

    int solid_before = _cell_solid(server, X, Y, Z);
    int built        = action_type == 0 && !solid_before;

    handle_block_action(server, player, action_type, (vector3i_t){(int) X, (int) Y, (int) Z},
                        (vector3f_t){(float) X, (float) Y, (float) Z}, player->movement.position, X, Y, Z);
    gamemode_terrain_changed(server, 0);

    int solid_after = _cell_solid(server, X, Y, Z);
    if (action_type != 0 && player->item == TOOL_SPADE && solid_before && !solid_after) {
        bots_on_dig(server, player, (int) X, (int) Y, (int) Z);
    }
    if (built && solid_after) {
        bots_on_build(server, player, (int) X, (int) Y, (int) Z);
    }
}

void receive_block_action(server_t* server, player_t* player, stream_t* data)
{
    uint8_t  sender = stream_read_u8(data);
    uint8_t  action = stream_read_u8(data);
    uint32_t x      = stream_read_u32(data);
    uint32_t y      = stream_read_u32(data);
    uint32_t z      = stream_read_u32(data);

    if (sender != player->id) {
        LOG_WARNING("Player %s (#%hhu) sent a block action with id #%hhu", player->name, player->id, sender);
    }
    game_player_block_action(server, player, action, x, y, z);
}
