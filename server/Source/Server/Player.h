/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */
#ifndef PLAYER_H
#define PLAYER_H

#include <Server/Structs/ServerStruct.h>

void on_new_player_connection(server_t* server, conn_t* conn, uint32_t connect_data);
/* Nonzero when Bans.json bans the connection's address (logged). IPv4 is matched by
   address or range, IPv6 by its /64. Expired bans are dropped. */
int player_banned(const conn_t* conn);
struct json_object;
/* Opens Bans.json and returns its root, with *array set to the "Bans" array (created
   in memory if missing). The caller frees the root with json_object_put. */
struct json_object* bans_open(struct json_object** array);
/* Text address for logs, plugins and admin tools. IPv4 or IPv6 as connected;
   player->ip is 0.0.0.0 for IPv6 players. */
void player_address(const player_t* player, char* out, size_t size);
int  player_sort(player_t* a, player_t* b);
void free_all_players(server_t* server);
void for_players(server_t* server);
void on_player_update(server_t* server, player_t* player);
void init_player(server_t*  server,
                 player_t*  player,
                 uint8_t    reset,
                 uint8_t    disconnect,
                 vector3f_t empty,
                 vector3f_t forward,
                 vector3f_t strafe,
                 vector3f_t height);
void set_player_respawn_point(server_t* server, player_t* player);
void player_face_objective(server_t* server, player_t* player);
/* Full health, grenades, blocks and ammo, and tell the client (a 1.0 client may
   otherwise keep stale low counters). */
void    player_restock(server_t* server, player_t* player);
uint8_t player_spawn_near(server_t* server, float x, float y, float z, vector3f_t* out);
/* Body position for a map spawn point (z is the floor block): that floor, or the
   next one up if the ground moved. */
uint8_t player_spawn_on_point(server_t* server, vector3f_t point, vector3f_t* out);
uint8_t is_water_column(server_t* server, uint16_t x, uint16_t y);
uint8_t get_player_unstuck(server_t* server, player_t* player);
uint8_t is_staff(server_t* server, player_t* player);
void    update_movement_and_grenades(server_t* server);

#endif
