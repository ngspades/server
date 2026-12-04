/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#include <Server/Classes.h>
#include <Server/Proto10/Rockets.h>
#include <Server/Server.h>
#include <Util/Enums.h>
#include <Util/Weapon.h>
#include <classes/classes.h>

typedef struct {
    int      weapon;
    int      clip;
    int      reserve;
    int      pellets;
    uint64_t delay_nano;
} gun_stats_t;

static const gun_stats_t guns[] = {
    {WEAPON_RIFLE, RIFLE_DEFAULT_CLIP, RIFLE_DEFAULT_RESERVE, 1, (uint64_t) NANO_IN_MILLI * 500},
    {WEAPON_SMG, SMG_DEFAULT_CLIP, SMG_DEFAULT_RESERVE, 1, (uint64_t) NANO_IN_MILLI * 100},
    {WEAPON_SHOTGUN, SHOTGUN_DEFAULT_CLIP, SHOTGUN_DEFAULT_RESERVE, 8, (uint64_t) NANO_IN_MILLI * 1000},
    {GAME_WEAPON_ROCKET, ROCKET_CLIP, ROCKET_RESERVE, 0, (uint64_t) (ROCKET_INTERVAL * NANO_IN_SECOND)},
    {GAME_WEAPON_REVOLVER, GAME_REVOLVER_CLIP, GAME_REVOLVER_RESERVE, 1,
        (uint64_t) NANO_IN_MILLI * GAME_REVOLVER_DELAY_MS},
};

/* The Marksman's rifle: one round, a long reload and a slow cycle. */
static const gun_stats_t sniper_gun = {
    WEAPON_RIFLE, GAME_SNIPER_CLIP, GAME_SNIPER_RESERVE, 1, (uint64_t) NANO_IN_MILLI * GAME_SNIPER_DELAY_MS};

static const gun_stats_t* find_gun(int weapon)
{
    for (size_t i = 0; i < sizeof guns / sizeof guns[0]; ++i) {
        if (guns[i].weapon == weapon) {
            return &guns[i];
        }
    }
    return NULL;
}

int weapon_class_sniper(player_t* player)
{
    if (player == NULL) {
        return 0;
    }
    const struct game_class_info* info = classes_of(get_server(), player);
    return info != NULL && info->weapon == WEAPON_RIFLE;
}

int weapon_is_sniper(player_t* player)
{
    return player != NULL && player->weapon == WEAPON_RIFLE && weapon_class_sniper(player);
}

/* Stats for the gun the player carries, using the sniper row when it applies. */
static const gun_stats_t* stats_for(player_t* player)
{
    return weapon_is_sniper(player) ? &sniper_gun : find_gun(player->weapon);
}

void set_default_player_ammo(player_t* player)
{
    const gun_stats_t* g = stats_for(player);
    if (g == NULL) {
        return;
    }
    player->weapon_clip     = (uint8_t) g->clip;
    player->weapon_reserve  = (uint8_t) g->reserve;
    player->default_clip    = g->clip;
    player->default_reserve = g->reserve;
}

void set_default_player_ammo_reserve(player_t* player)
{
    const gun_stats_t* g = stats_for(player);
    if (g != NULL) {
        player->weapon_reserve = (uint8_t) g->reserve;
    }
}

void set_default_player_pellets(player_t* player)
{
    const gun_stats_t* g = find_gun(player->weapon);
    int pellets          = g != NULL ? g->pellets : 0;
    if (player->weapon_pellets != pellets) {
        player->weapon_pellets = pellets;
    }
}

uint64_t get_player_weapon_delay_nano(player_t* player)
{
    const gun_stats_t* g = stats_for(player);
    return g != NULL ? g->delay_nano : 0;
}
