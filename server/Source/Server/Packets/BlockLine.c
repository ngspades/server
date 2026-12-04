/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */
#include <Server/EventLog.h>
#include <Server/GameApi.h>
#include <Server/Gamemodes/Gamemode.h>
#include <Server/Packets/ReceivePackets.h>
#include <Server/Plugins.h>
#include <Server/Proto10/Bridge.h>
#include <Server/Proto10/World.h>
#include <Server/Server.h>
#include <Util/Checks/BlockChecks.h>
#include <Util/Checks/PlayerChecks.h>
#include <Util/Checks/PositionChecks.h>
#include <Util/Checks/TimeChecks.h>
#include <Util/Checks/VectorChecks.h>
#include <Util/Enums.h>
#include <Util/Line.h>
#include <Util/Log.h>
#include <Util/Nanos.h>

#define LINE_REACH 4

/* The whole line is one edit: every cell must be allowed before any changes. */
static int _line_allowed(server_t* server, player_t* player, const vector3i_t* cells, int n)
{
    for (int i = 0; i < n; i++) {
        int x = cells[i].x, y = cells[i].y, z = cells[i].z;
        if (!gamemode_cell_editable(server, x, y, z)) {
            evt_log(player, "block", "action=build_line cell=%d,%d,%d accepted=0 why=protected", x, y, z);
            return 0;
        }
        if (!plugins_on_build(server, player, x, y, z)) {
            return 0;
        }
    }
    return 1;
}

void game_player_block_line(server_t* server, player_t* player, vector3i_t start, vector3i_t end)
{
    if (player->sprinting) {
        return;
    }

    uint64_t now = get_nanos();
    if (player->blocks == 0 || !player->can_build || !server->global_ab || player->item != TOOL_BLOCK) {
        return;
    }
    if (!diff_is_older_then(now, &player->timers.since_last_block_plac, BLOCK_DELAY)) {
        return;
    }
    if (!diff_is_older_then_dont_update(now, player->timers.since_last_block_dest, BLOCK_DELAY)
        || !diff_is_older_then_dont_update(now, player->timers.since_last_3block_dest, BLOCK_DELAY)) {
        return;
    }

    if (!is_block_placable(server, start) || !is_block_placable(server, end)) {
        return;
    }

    vector3f_t fs = {(float) start.x, (float) start.y, (float) start.z};
    vector3f_t fe = {(float) end.x, (float) end.y, (float) end.z};
    if (distance_in_3d(fe, player->movement.position) > LINE_REACH
        || distance_in_3d(fs, player->locAtClick) > LINE_REACH || !valid_pos_v3f(server, fs)
        || !valid_pos_v3f(server, fe)) {
        return;
    }

    vector3i_t* cells = server->s_map.result_line;
    int         n     = line_get_blocks(&start, &end, cells);

    if (!_line_allowed(server, player, cells, n)) {
        return;
    }

    player->blocks -= n;
    proto10_bridge_wallet(server, player);

    for (int i = 0; i < n; i++) {
        map_set_color(&server->s_map.map, cells[i].x, cells[i].y, cells[i].z, player->tool_color.raw);
        proto10_world_cell(server, cells[i].x, cells[i].y, cells[i].z, P10_WORLD_CAUSE_PLAYER);
    }

    gamemode_terrain_changed(server, 1);
}

void receive_block_line(server_t* server, player_t* player, stream_t* data)
{
    uint8_t sender = stream_read_u8(data);
    if (sender != player->id) {
        LOG_WARNING("Player %s (#%hhu) sent a block line with id #%hhu", player->name, player->id, sender);
    }
    vector3i_t a, b;
    a.x = (int) stream_read_u32(data);
    a.y = (int) stream_read_u32(data);
    a.z = (int) stream_read_u32(data);
    b.x = (int) stream_read_u32(data);
    b.y = (int) stream_read_u32(data);
    b.z = (int) stream_read_u32(data);
    game_player_block_line(server, player, a, b);
}
