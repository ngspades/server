/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#include <Util/Checks/PositionChecks.h>
#include <assert.h>
#include <math.h>

uint32_t distance_in_3d(vector3f_t vector1, vector3f_t vector2)
{
    float dx = vector1.x - vector2.x;
    float dy = vector1.y - vector2.y;
    float dz = vector1.z - vector2.z;
    float d  = sqrtf(dx * dx + dy * dy + dz * dz);
    assert(!isnan(d));
    return (uint32_t) d;
}

uint32_t distance_in_2d(vector3f_t vector1, vector3f_t vector2)
{
    float dx = vector1.x - vector2.x;
    float dy = vector1.y - vector2.y;
    float d  = sqrtf(dx * dx + dy * dy);
    assert(!isnan(d));
    return (uint32_t) d;
}

uint8_t collision_3d(vector3f_t vector1, vector3f_t vector2, uint8_t distance)
{
    int close = fabsf(vector1.x - vector2.x) < distance
        && fabsf(vector1.y - vector2.y) < distance
        && fabsf(vector1.z - vector2.z) < distance;
    return close ? 0 : 1;
}

uint8_t valid_pos_3i(server_t* server, int x, int y, int z)
{
    const map_store_t* m = &server->s_map.map;
    return (uint8_t) (x >= 0 && x < m->size_x && y >= 0 && y < m->size_y && z >= 0 && z < m->size_z);
}

uint8_t valid_pos_v3i(server_t* server, vector3i_t pos)
{
    return valid_pos_3i(server, pos.x, pos.y, pos.z);
}

uint8_t valid_pos_3f(server_t* server, float x, float y, float z)
{
    const map_store_t* m = &server->s_map.map;
    return (uint8_t) (x >= 0 && x < m->size_x && y >= 0 && y < m->size_y && z >= 0 && z < m->size_z);
}

uint8_t valid_pos_v3f(server_t* server, vector3f_t pos)
{
    return valid_pos_3f(server, pos.x, pos.y, pos.z);
}

uint8_t valid_pos_v3f_below_z(server_t* server, vector3f_t pos)
{
    const map_store_t* m = &server->s_map.map;
    return (uint8_t) (pos.x >= 0 && pos.x < m->size_x && pos.y >= 0 && pos.y < m->size_y
                      && pos.z >= -4 && pos.z < m->size_z);
}

uint8_t valid_player_pos(server_t* server, player_t* player, float X, float Y, float Z)
{
    map_store_t* m = &server->s_map.map;

    if (!(X >= 0 && X < m->size_x && Y >= 0 && Y < m->size_y && Z >= -4 && Z <= m->size_z)) {
        return 0;
    }

    /* Z grows downwards: the body covers Z, Z+1 and (standing) Z+2. */
    int cx = (int) X;
    int cy = (int) Y;
    int s0 = (Z < 0) ? 0 : map_solid(m, cx, cy, (int) Z);
    int s1 = (Z + 1 < 0) ? 0 : map_solid(m, cx, cy, (int) (Z + 1));
    int s2 = (Z + 2 < 0) ? 0 : map_solid(m, cx, cy, (int) (Z + 2));

    if (s0) {
        return 0;
    }
    if (s2 && Z != m->size_z - 3 && !player->crouching) {
        return 0;
    }
    if (s1 && !(Z == m->size_z - 2 && player->crouching)) {
        return 0;
    }
    return 1;
}
