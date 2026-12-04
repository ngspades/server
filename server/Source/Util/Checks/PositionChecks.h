/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#ifndef POSITIONCHECKS_H
#define POSITIONCHECKS_H

#include <Server/Structs/ServerStruct.h>

/* Distances are truncated to whole units. */
uint32_t distance_in_3d(vector3f_t vector1, vector3f_t vector2);
uint32_t distance_in_2d(vector3f_t vector1, vector3f_t vector2);
/* Inverted on purpose: returns 1 when the points are NOT within `distance`
 * of each other on every axis, 0 when they are. */
uint8_t collision_3d(vector3f_t vector1, vector3f_t vector2, uint8_t distance);
/* Map bounds tests. */
uint8_t valid_pos_v3i(server_t* server, vector3i_t pos);
uint8_t valid_pos_v3f(server_t* server, vector3f_t pos);
/* Like valid_pos_v3f but allows z down to -4 (above the world roof). */
uint8_t valid_pos_v3f_below_z(server_t* server, vector3f_t pos);
uint8_t valid_pos_3i(server_t* server, int x, int y, int z);
uint8_t valid_pos_3f(server_t* server, float x, float y, float z);
/* Whether a player body referenced at (X, Y, Z) fits in the world. */
uint8_t valid_player_pos(server_t* server, player_t* player, float X, float Y, float Z);

#endif
