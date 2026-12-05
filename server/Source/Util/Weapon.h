/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#ifndef WEAPON_H
#define WEAPON_H

#include <Server/Structs/CommandStruct.h>
#include <stdint.h>

/* A sniper is a Marksman-class player holding the rifle. */
int weapon_is_sniper(player_t* player);
/* Whether the player's class has the rifle as its primary weapon. */
int weapon_class_sniper(player_t* player);
void set_default_player_ammo(player_t* player);
void set_default_player_ammo_reserve(player_t* player);
void set_default_player_pellets(player_t* player);
/* Time between shots of the player's current gun, in nanoseconds (0 if unknown). */
uint64_t get_player_weapon_delay_nano(player_t* player);

#endif
