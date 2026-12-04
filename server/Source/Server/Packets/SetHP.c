/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */
#include <Server/Assists.h>
#include <Server/Bots.h>
#include <Server/Conduct.h>
#include <Server/EventLog.h>
#include <Server/Gamemodes/Gamemode.h>
#include <Server/Legacy/Ext075.h>
#include <Server/Legacy/Wire075.h>
#include <Server/Packets/Packets.h>
#include <Server/Plugins.h>
#include <Server/Profile.h>
#include <Server/Proto10/Bridge.h>
#include <Server/Server.h>
#include <Server/SpawnProtect.h>
#include <Util/Nanos.h>

void send_set_hp(server_t* server, player_t* player, player_t* player_hit, long hp_chnage, uint8_t type_of_damage,
                 uint8_t kill_reason, uint8_t respawn_time, uint8_t is_grenade, vector3f_t position)
{
    player_t* attacker = player;
    player_t* victim   = player_hit;
    long      amount   = hp_chnage;
    int       self     = attacker->id == victim->id;
    int       weapon   = type_of_damage != 0;

    if (server->protocol.num_players == 0 || victim->team == TEAM_SPECTATOR) {
        return;
    }
    if (!attacker->allow_team_killing && attacker->team == victim->team && !self) {
        return;
    }

    /* environment damage is never stopped by spawn protection */
    if (!self && weapon && attacker->team != victim->team && spawnprotect_active(victim)) {
        evt_log(attacker, "hit_refused", "target=%s why=spawn_protect", victim->name);
        return;
    }

    /* a thrown grenade still kills after its thrower died, not after it left */
    int attacker_acts = attacker->alive || (is_grenade && attacker->state != STATE_DISCONNECTED);
    if (!((attacker->allow_killing && server->global_ak && attacker_acts) || !weapon)) {
        return;
    }

    if (!attacker->alive && weapon) {
        evt_log(attacker, "grenade", "action=dead_thrower_hit victim=%s damage=%ld", victim->name, amount);
    }

    /* mode scaling, then the plugin (which may veto or rewrite) */
    amount = gamemode_hit_damage(server, attacker, victim, amount, kill_reason);
    if (amount > 0 && !plugins_on_damage(server, attacker, victim, &amount, kill_reason)) {
        return;
    }

    if (amount > victim->hp) {
        amount = victim->hp;
    }
    victim->hp -= (int) amount;

    if (amount > 0) {
        if (!self) {
            attacker->hits++;
        }
        conduct_on_damage(server, attacker, victim, amount);
        victim->hurt_at = get_nanos();
        bots_on_damage(server, attacker, victim);
        assists_on_damage(attacker, victim, amount);
    }
    evt_damage(attacker, victim, amount, type_of_damage);

    if (profile_is_075() && amount != 0) {
        ext075_on_damage(server, (weapon && !self) ? attacker : NULL, victim, (int) amount);
    }

    if (victim->hp < 0) {
        victim->hp = 0;
    } else if (victim->hp > 100) {
        victim->hp = 100;
    }

    if (victim->hp == 0) {
        send_kill_action_packet(server, attacker, victim, kill_reason, respawn_time, 0);
    } else if (victim->hp < 100) {
        if (profile_is_075()) {
            legacy_send_set_hp(attacker, victim, type_of_damage, is_grenade, position);
            ext075_player_changed(server, victim);
        } else {
            proto10_bridge_damage(server, attacker, victim, amount, type_of_damage, is_grenade, kill_reason,
                                  position);
        }
    }
}
