/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */
#include <Server/EventLog.h>
#include <Server/GameApi.h>
#include <Server/Gamemodes/Gamemode.h>
#include <Server/Packets/Packets.h>
#include <Server/Packets/ReceivePackets.h>
#include <Server/Plugins.h>
#include <Server/Proto10/Bridge.h>
#include <Server/Server.h>
#include <Util/Log.h>
#include <Util/Weapon.h>

#define WEAPON_SWAP_KILL_REASON 6
#define WEAPON_SWAP_KILL_KILLER_KIND 5

/* Countdown phase: swap without penalty and refill the magazine. */
static void _swap_for_free(player_t* player, uint8_t weapon)
{
    player->weapon = weapon;
    set_default_player_ammo(player);
    set_default_player_pellets(player);
    player->reloading = 0;
    evt_log(player, "arena", "action=weapon_swap weapon=%d instant=1", (int) weapon);
    /* the 1.0 protocol only transmits the gun type inside a Create packet */
    proto10_bridge_body_recreate(player);
}

/* Normal play: the player pays with a visible suicide. */
static void _swap_by_suicide(server_t* server, player_t* player, uint8_t weapon)
{
    player->weapon = weapon;
    send_kill_action_packet(server, player, player, WEAPON_SWAP_KILL_REASON, WEAPON_SWAP_KILL_KILLER_KIND, 0);
    player->state = STATE_WAITING_FOR_RESPAWN;
}

void game_player_change_weapon(server_t* server, player_t* player, uint8_t weapon)
{
    if (weapon == player->weapon || !plugins_on_weapon(server, player, weapon)) {
        return;
    }

    if (gamemode_weapon_change_instant(server, player)) {
        _swap_for_free(player, weapon);
    } else {
        _swap_by_suicide(server, player, weapon);
    }
}

void receive_change_weapon(server_t* server, player_t* player, stream_t* data)
{
    uint8_t claimed = stream_read_u8(data);
    uint8_t chosen  = stream_read_u8(data);
    if (claimed != player->id) {
        LOG_WARNING("Player %s (#%hhu) sent a weapon change with id #%hhu", player->name, player->id, claimed);
    }
    game_player_change_weapon(server, player, chosen);
}
