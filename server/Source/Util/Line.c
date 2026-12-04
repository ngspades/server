/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#include <Server/Server.h>
#include <Util/Line.h>
#include <stdlib.h>

#define MAX_LINE_LENGTH 50
#define NEVER_CROSSES   (0x3FFFFFFF / 1024)

int line_get_blocks(const vector3i_t* v1, const vector3i_t* v2, vector3i_t* result)
{
    const int start[3] = {v1->x, v1->y, v1->z};
    const int goal[3]  = {v2->x, v2->y, v2->z};
    const map_store_t* map = &get_server()->s_map.map;
    const int limit[3] = {map->size_x, map->size_y, map->size_z};

    int step[3], span[3];
    for (int k = 0; k < 3; ++k) {
        int d   = goal[k] - start[k];
        step[k] = d < 0 ? -1 : 1;
        span[k] = abs(d);
    }

    /* Dominant axis: ties go to x, then y, then z. */
    int dom;
    if (span[0] >= span[1] && span[0] >= span[2]) {
        dom = 0;
    } else if (span[1] >= span[2]) {
        dom = 1;
    } else {
        dom = 2;
    }

    int next[3], inc[3];
    for (int k = 0; k < 3; ++k) {
        if (k == dom) {
            next[k] = 512;
        } else if (span[k] == 0) {
            next[k] = NEVER_CROSSES;
        } else {
            next[k] = span[dom] * 512 / span[k];
        }
        inc[k] = next[k] * 2;
    }

    int cur[3] = {start[0], start[1], start[2]};
    int count  = 0;

    for (;;) {
        result[count].x = cur[0];
        result[count].y = cur[1];
        result[count].z = cur[2];
        ++count;

        if (count >= MAX_LINE_LENGTH || (cur[0] == goal[0] && cur[1] == goal[1] && cur[2] == goal[2])) {
            break;
        }

        int axis;
        if (next[2] <= next[0] && next[2] <= next[1]) {
            axis = 2;
        } else if (next[0] < next[1]) {
            axis = 0;
        } else {
            axis = 1;
        }

        cur[axis] += step[axis];
        if (cur[axis] >= limit[axis]) {
            break;
        }
        next[axis] += inc[axis];
    }
    return count;
}
