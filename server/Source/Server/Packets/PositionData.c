/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */
#include <Server/Anticheat.h>
#include <Server/EventLog.h>
#include <Server/GameApi.h>
#include <Server/Gamemodes/Gamemode.h>
#include <Server/Legacy/Wire075.h>
#include <Server/Packets/ReceivePackets.h>
#include <Server/Profile.h>
#include <Server/Server.h>
#include <Util/Checks/PositionChecks.h>
#include <Util/Checks/VectorChecks.h>
#include <Util/Log.h>
#include <physics/solid.h>
#include <uthash/uthash.h>

/* Moves further than this between two reports (in map cells) are treated as
 * a glitch or a teleport attempt and discarded. */
#define MAX_REPORT_JUMP 6

/* True when the stored position lies inside rock: the voxel it occupies and
 * the two beneath it are all solid. A new report is refused from there. */
static int _buried(server_t* server, const vector3f_t* at)
{
    float depth = at->z;
    if (depth <= 0 || depth > (float) (server->s_map.map.size_z - 2)) {
        return 0;
    }
    uint16_t col_x = (uint16_t) at->x, col_y = (uint16_t) at->y, layer = (uint16_t) depth;

    for (int below = 0; below < 3; below++) {
        if (!map_solid(&server->s_map.map, col_x, col_y, layer + below)) {
            return 0;
        }
    }
    return 1;
}

/* Players that can push this one around: alive, in play and on a real team. */
static int _is_obstacle(const player_t* self, const player_t* candidate)
{
    if (candidate == self || !candidate->alive || candidate->state != STATE_READY) {
        return 0;
    }
    return candidate->team == TEAM_A || candidate->team == TEAM_B;
}

/* 1.0 only: bend the reported x,y so that it does not end up inside another
 * body, keeping players solid with respect to each other. */
static void _clip_against_players(server_t* server, player_t* player, vector3f_t* pos)
{
    const vector3f_t from = player->movement.position;
    const float      reach = GAME_SOLID_DIST_REPORT;
    player_t *       other, *tmp;

    HASH_ITER(hh, server->players, other, tmp)
    {
        if (!_is_obstacle(player, other)) {
            continue;
        }
        const vector3f_t there = other->movement.position;
        if (game_solid_height(from.z, there.z)) {
            float gap_x = from.x - there.x;
            float gap_y = from.y - there.y;
            /* already inside each other: the way out must stay open */
            if (!(gap_x * gap_x + gap_y * gap_y < reach * reach)) {
                float order = (player->id < other->id) ? 1.0f : -1.0f;
                if (game_solid_clip(from.x, from.y, &pos->x, &pos->y, there.x, there.y, reach, 0.0f, order)) {
                    evt_log(player, "proto10", "solid_players_clipped other=%d", (int) other->id);
                }
            }
        }
    }
}

void game_player_move(server_t* server, player_t* player, vector3f_t position)
{
    if (!valid_vec3f(position)) {
        anticheat_report(server, player, ANTICHEAT_POSITION, 0, "non_finite");
        return;
    }

    vector3f_t* known = &player->movement.position;

    if (distance_in_3d(*known, position) >= MAX_REPORT_JUMP) {
        /* unbelievable: only the old protocol gets the position pushed back */
        if (profile_is_075()) {
            legacy_send_position(player, known->x, known->y, known->z);
        }
        return;
    }

    if (_buried(server, known)) {
        return;
    }

    int collide = !profile_is_075() && player->alive
               && (gamemode_player_rules(server, player) & GM_RULE_SOLID_PLAYERS);
    if (collide) {
        _clip_against_players(server, player, &position);
    }

    player->movement.prev_position = *known;
    *known                         = position;

    if (valid_player_pos(server, player, position.x, position.y, position.z)) {
        player->movement.prev_legit_pos = *known;
    }
}

void receive_position_data(server_t* server, player_t* player, stream_t* data)
{
    vector3f_t reported = {0};
    reported.x          = stream_read_f(data);
    reported.y          = stream_read_f(data);
    reported.z          = stream_read_f(data);
    game_player_move(server, player, reported);
}
