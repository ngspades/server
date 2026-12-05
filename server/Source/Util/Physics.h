/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#ifndef PHYSICS_H
#define PHYSICS_H

#include <Server/Structs/ServerStruct.h>
#include <Util/Types.h>

/* Body part indices used by hit detection. */
enum damage_index { BODY_TORSO, BODY_HEAD, BODY_ARMS, BODY_LEGS, BODY_MELEE };

float physics_distance_3d(float x1, float y1, float z1, float x2, float y2, float z2);
/* Is `otherPos` inside the cone of the given tolerance around the line of fire? */
int physics_validate_hit(vector3f_t shooter, vector3f_t orientation, vector3f_t otherPos, float tolerance);

/* Jump speed and the landing speed from which falls hurt: the 0.75 values.
 * The variables below start out with these and may be overridden by the
 * [gameplay] config keys (Server/GameplayPhysics.c). */
#define PHYSICS_JUMP_VELOCITY        0.36f
#define PHYSICS_FALL_DAMAGE_VELOCITY 0.58f
#define PHYSICS_FALL_DAMAGE_SCALAR   4096
extern float physics_jump_velocity;
extern float physics_fall_damage_velocity;

/* Line of sight: 1 when nothing solid is met (only the first 32 cells are tested). */
long physics_can_see(server_t* server, float x0, float y0, float z0, float x1, float y1, float z1);
/* Strict version: 1 when no solid cell lies on the segment, every cell walked. */
uint8_t physics_line_clear(server_t* server, float x0, float y0, float z0, float x1, float y1, float z1);
/* Casts a ray along the direction (x1,y1,z1) for `length`; on a hit stores the cell and returns 1. */
long physics_cast_ray(server_t* server, float x0, float y0, float z0, float x1, float y1, float z1, float length,
    long* x, long* y, long* z);

void physics_reorient_player(player_t* player, vector3f_t* orientation);
int  physics_try_uncrouch(server_t* server, player_t* player);
void physics_box_clip_move(server_t* server, player_t* player, physics_t* physics);
/* Returns fall damage (>0), -1 for "fall sound only", 0 otherwise. */
long physics_move_player(server_t* server, player_t* player, physics_t* physics);
/* Returns 0 flying, 1 bounced, 2 bounced hard. */
int physics_move_grenade(server_t* server, grenade_t* grenade, physics_t* physics);

#endif
