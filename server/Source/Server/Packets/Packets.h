/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */
#ifndef PACKETS_H
#define PACKETS_H

#include <Server/Structs/ServerStruct.h>
#include <Util/DataStream.h>
#include <Util/Line.h>
#include <Util/Queue.h>
#include <Util/Types.h>

/* The server speaks protocol 1.0 plus the 0.75 profile. The functions below
 * keep the names they had when they were 0.75 packet senders; today each one
 * applies its change to the game state and then calls the 1.0 hook (and, on
 * the 0.75 profile, the legacy sender). */

/* Has the gun in hand been up long enough to fire? */
uint8_t player_gun_raised(player_t* player, uint64_t now);

/* May this claimed hit (gun or spade) count? Writes the ray-cast cell to
 * *x, *y, *z. */
uint8_t allow_shot(server_t* server, player_t* player, player_t* player_hit, uint64_t time_now, float distance,
                   long* x, long* y, long* z, vector3f_t shot_pos, vector3f_t shot_orien, vector3f_t hit_pos,
                   vector3f_t shot_eye_pos, uint8_t last_round);

/* A player is going away; the caller frees it and fixes the counters. */
void send_player_left(server_t* server, player_t* player);

/* Applies a death and tells everybody. */
void send_kill_action_packet(server_t* server, player_t* killer, player_t* player, uint8_t killReason,
                             uint8_t respawnTime, uint8_t makeInvisible);

/* Applies damage (environment when type_of_damage is 0) and kills at 0 hp. */
void send_set_hp(server_t* server, player_t* player, player_t* player_hit, long hp_chnage, uint8_t type_of_damage,
                 uint8_t kill_reason, uint8_t respawn_time, uint8_t is_grenade, vector3f_t position);

/* Spawns a player (defined in Server/Player.c). */
void send_respawn(server_t* server, player_t* respawn_player);

#endif
