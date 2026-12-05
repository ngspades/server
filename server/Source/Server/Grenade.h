/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */
#ifndef GRENADE_H
#define GRENADE_H

#include <Server/Structs/ServerStruct.h>

/* Neighbour positions of a block, used when checking grenade collision. */
vector3i_t* getGrenadeNeighbors(vector3i_t pos);
/* Damage this grenade deals to the player. */
uint8_t get_grenade_damage(server_t* server, player_t* damaged_player, grenade_t* grenade);
/* Advances one player's grenades by a tick (fuse, movement, explosion). */
void handle_grenade(server_t* server, player_t* player);
/* Removes every live grenade. */
void grenades_clear_all(server_t* server);
/* Damage an explosion at a point deals to the player. */
uint8_t explosion_damage_at(server_t* server, player_t* damaged_player, vector3f_t at);
/* Explosion with a crater: damages players and removes blocks. Returns a count. */
int explosion_blast(server_t* server, player_t* attacker, vector3f_t pos, int crater,
                    float damage_scale, float self_scale, uint8_t kill_reason, const char* cause);
/* Same, with retail damage falloff (peak damage and radius). */
int explosion_blast_retail(server_t* server, player_t* attacker, vector3f_t pos, int crater,
                           float peak, float radius, float self_scale, uint8_t kill_reason, const char* cause);

#endif
