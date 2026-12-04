/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */
#include <Server/Anticheat.h>
#include <Server/GameApi.h>
#include <Server/Packets/ReceivePackets.h>
#include <Server/Server.h>
#include <Util/Checks/VectorChecks.h>
#include <Util/Physics.h>
#include <math.h>

void game_player_look(server_t* server, player_t* player, vector3f_t forward_orientation)
{
    vector3f_t v = forward_orientation;

    if (v.x + v.y + v.z == 0) {
        return;
    }
    if (!valid_vec3f(v)) {
        anticheat_report(server, player, ANTICHEAT_ORIENTATION, 0, "non_finite");
        return;
    }

    /* longer vectors are brought down to unit length; shorter ones are kept */
    float len = sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
    if (len > 1) {
        v.x /= len;
        v.y /= len;
        v.z /= len;
    }
    player->movement.forward_orientation = v;
    physics_reorient_player(player, &player->movement.forward_orientation);
}

void receive_orientation_data(server_t* server, player_t* player, stream_t* data)
{
    vector3f_t v;
    v.x = stream_read_f(data);
    v.y = stream_read_f(data);
    v.z = stream_read_f(data);
    game_player_look(server, player, v);
}
