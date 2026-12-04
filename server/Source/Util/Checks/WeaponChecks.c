/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#include <Server/Staff.h>
#include <Util/Checks/TimeChecks.h>
#include <Util/Checks/WeaponChecks.h>
#include <Util/Enums.h>
#include <Util/Weapon.h>
#include <classes/classes.h>

#define MICRO_ALLOWANCE (NANO_IN_MILLI * 5)
#define GUN_HIT_SLACK   (NANO_IN_MILLI * 50)

#define MSG_AMMO   "Player %s (#%hhu) probably has hack to have more ammo"
#define MSG_RAPID  "Player %s (#%hhu) probably has rapid shooting hack"
#define MSG_SWITCH "Player %s (#%hhu) tried to switch tools and destroy blocks faster then allowed"

static uint64_t rifle_delay(player_t* player)
{
    return weapon_is_sniper(player) ? (uint64_t) NANO_IN_MILLI * GAME_SNIPER_DELAY_MS : RIFLE_DELAY;
}

/* An empty gun cannot have fired within the last 10 ms. */
static int empty_but_firing(player_t* player, uint64_t time_now)
{
    return player->weapon_clip == 0
        && !diff_is_older_then_dont_update(
            time_now, player->timers.since_last_primary_weapon_input, (uint64_t) NANO_IN_MILLI * 10);
}

static int tools_idle(player_t* player, uint64_t time_now)
{
    const __typeof__(player->timers)* t = &player->timers;
    return diff_is_older_then_dont_update(time_now, t->since_last_block_dest, SPADE_DELAY)
        && diff_is_older_then_dont_update(time_now, t->since_last_3block_dest, SPADE_DELAY)
        && diff_is_older_then_dont_update(time_now, t->since_last_block_plac, SPADE_DELAY);
}

uint8_t block_action_weapon_checks(server_t* server, player_t* player, uint64_t time_now)
{
    uint64_t* gun_timer = &player->timers.since_last_block_dest_with_gun;
    const char* complaint = NULL;

    if (empty_but_firing(player, time_now)) {
        complaint = MSG_AMMO;
    } else if (player->weapon == WEAPON_RIFLE) {
        if (!diff_is_older_then(time_now, gun_timer, rifle_delay(player) - MICRO_ALLOWANCE)) {
            complaint = MSG_RAPID;
        }
    } else if (player->weapon == WEAPON_SMG) {
        if (!diff_is_older_then(time_now, gun_timer, SMG_DELAY - MICRO_ALLOWANCE)) {
            complaint = MSG_RAPID;
        }
    } else if (player->weapon == WEAPON_SHOTGUN) {
        if (!diff_is_older_then(time_now, gun_timer, SHOTGUN_DELAY - MICRO_ALLOWANCE)) {
            complaint = MSG_RAPID;
        }
    }
    /* Spec: an else-if chain, so the tool-switch test only runs when no
     * earlier branch matched at all (e.g. revolver or rocket). */
    else if (!tools_idle(player, time_now)) {
        complaint = MSG_SWITCH;
    }

    if (complaint != NULL) {
        send_message_to_staff(server, complaint, player->name, player->id);
        return 0;
    }
    return 1;
}

uint8_t block_action_weapon_checks_paced(server_t* server, player_t* player, uint64_t time_now)
{
    uint64_t delay = 0;
    switch ((int) player->weapon) {
        case WEAPON_RIFLE:
            delay = rifle_delay(player);
            break;
        case WEAPON_SMG:
            delay = SMG_DELAY;
            break;
        case WEAPON_SHOTGUN:
            delay = SHOTGUN_DELAY;
            break;
        case GAME_WEAPON_REVOLVER:
            delay = (uint64_t) GAME_REVOLVER_DELAY_MS * NANO_IN_MILLI;
            break;
        default:
            break;
    }

    if (empty_but_firing(player, time_now)) {
        send_message_to_staff(server, MSG_AMMO, player->name, player->id);
        return 0;
    }
    if (time_now + GUN_HIT_SLACK < player->timers.gun_hit_due) {
        send_message_to_staff(server, MSG_RAPID, player->name, player->id);
        return 0;
    }
    if (!tools_idle(player, time_now)) {
        send_message_to_staff(server, MSG_SWITCH, player->name, player->id);
        return 0;
    }

    uint64_t from = (time_now > GUN_HIT_SLACK) ? time_now - GUN_HIT_SLACK : 0;
    if (player->timers.gun_hit_due > from) {
        from = player->timers.gun_hit_due;
    }
    player->timers.gun_hit_due                     = from + delay;
    player->timers.since_last_block_dest_with_gun = time_now;
    return 1;
}
