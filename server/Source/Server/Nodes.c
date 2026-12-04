/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */
#include <Server/Nodes.h>

#include <Server/Gamemodes/Gamemode.h>
#include <Server/Proto10/World.h>
#include <Server/Structs/ServerStruct.h>
#include <Util/Alloc.h>
#include <Util/Checks/PositionChecks.h>
#include <Util/Log.h>
#include <stdlib.h>

#define NODE_CHECK_MAX 100000

vector3i_t* get_neighbours(vector3i_t pos)
{
    static vector3i_t around[6];
    static const int  step[6][3] = {{0, 0, -1}, {0, -1, 0}, {0, 1, 0}, {-1, 0, 0}, {1, 0, 0}, {0, 0, 1}};
    for (int i = 0; i < 6; i++) {
        around[i].x = pos.x + step[i][0];
        around[i].y = pos.y + step[i][1];
        around[i].z = pos.z + step[i][2];
    }
    return around;
}

/* scratch memory kept between calls */
static uint8_t*    seen_bits;
static size_t      seen_cells;
static vector3i_t* todo;
static size_t      todo_len, todo_cap;
static vector3i_t* reached;
static size_t      reached_len, reached_cap;

static int grow(vector3i_t** buf, size_t* cap, size_t need)
{
    if (need <= *cap) {
        return 1;
    }
    size_t n = *cap ? *cap : 4096;
    while (n < need) {
        n *= 2;
    }
    vector3i_t* bigger = realloc(*buf, n * sizeof **buf);
    if (bigger == NULL) {
        return 0;
    }
    *buf = bigger;
    *cap = n;
    return 1;
}

uint8_t check_node(server_t* server, vector3i_t position)
{
    map_store_t* map = &server->s_map.map;
    if (valid_pos_v3i(server, position) && !map_solid(map, position.x, position.y, position.z)) {
        return 1;
    }

    size_t cells = (size_t) map->size_x * map->size_y * map->size_z;
    if (seen_bits == NULL || cells != seen_cells) {
        free(seen_bits);
        seen_bits = calloc((cells + 7) / 8, 1);
        if (seen_bits == NULL) {
            seen_cells = 0;
            return 1;
        }
        seen_cells = cells;
    }

    todo_len    = 0;
    reached_len = 0;
    uint8_t held = 0;

    if (!grow(&todo, &todo_cap, 1)) {
        return 1;
    }
    todo[todo_len++] = position;

    while (todo_len > 0 && !held) {
        if (reached_len >= NODE_CHECK_MAX) {
            LOG_INFO("Collapse check stopped at %d cells: the structure is held", NODE_CHECK_MAX);
            held = 1;
            break;
        }
        vector3i_t cur = todo[--todo_len];
        if (cur.z >= map->size_z - 2 || !gamemode_cell_editable(server, cur.x, cur.y, cur.z)) {
            held = 1;
            break;
        }
        size_t id = ((size_t) cur.x * map->size_y + cur.y) * map->size_z + cur.z;
        if (seen_bits[id >> 3] & (1u << (id & 7))) {
            continue;
        }
        seen_bits[id >> 3] |= (uint8_t) (1u << (id & 7));
        if (!grow(&reached, &reached_cap, reached_len + 1)) {
            held = 1;
            break;
        }
        reached[reached_len++] = cur;

        vector3i_t* around = get_neighbours(cur);
        for (int i = 0; i < 6; i++) {
            if (!map_solid(map, around[i].x, around[i].y, around[i].z)) {
                continue;
            }
            if (!grow(&todo, &todo_cap, todo_len + 1)) {
                held = 1;
                break;
            }
            todo[todo_len++] = around[i];
        }
    }

    for (size_t i = 0; i < reached_len; i++) {
        vector3i_t c  = reached[i];
        size_t     id = ((size_t) c.x * map->size_y + c.y) * map->size_z + c.z;
        seen_bits[id >> 3] &= (uint8_t) ~(1u << (id & 7));
        if (!held && valid_pos_v3i(server, c)) {
            map_set_air(map, c.x, c.y, c.z);
            proto10_world_cell(server, c.x, c.y, c.z, P10_WORLD_CAUSE_COLLAPSE);
        }
    }
    return held;
}
