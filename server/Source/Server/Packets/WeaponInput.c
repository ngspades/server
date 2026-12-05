/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */
#include <Server/Classes.h>
#include <Server/GameApi.h>
#include <Server/Legacy/Wire075.h>
#include <Server/Packets/Packets.h>
#include <Server/Profile.h>
#include <Server/Proto10/Mount.h>
#include <Server/Server.h>
#include <Server/Staff.h>
#include <Util/Checks/PlayerChecks.h>
#include <Util/Checks/TimeChecks.h>
#include <Util/Enums.h>
#include <Util/Log.h>
#include <Util/Nanos.h>
#include <Util/Notice.h>
#include <Util/Weapon.h>
#include <stdio.h>
#include <uthash/uthash.h>

/* Tell every staff member who has finished joining that this player's aim
 * did not move between two shots, which is a sign of recoil removal. */
static void _warn_no_recoil(server_t* server, player_t* shooter)
{
    player_t *member, *next;
    HASH_ITER(hh, server->players, member, next)
    {
        if (!is_past_join_screen(member) || !is_staff(server, member)) {
            continue;
        }
        send_server_notice(member, 0, "WARNING. Player %d may be using no recoil", (int) shooter->id);
    }
}

static int _same_aim(const movement_t* mv)
{
    const vector3f_t* a = &mv->previous_orientation;
    const vector3f_t* b = &mv->forward_orientation;
    return a->x == b->x && a->y == b->y && a->z == b->z;
}

/* A shot attempt with ammunition left: once the weapon's cooldown has run out
 * the round is consumed, and an emptied magazine drops both triggers. */
static void _gun_trigger(server_t* server, player_t* player, uint8_t* primary, uint8_t* secondary, uint64_t now)
{
    const uint64_t cooldown = get_player_weapon_delay_nano(player);

    if (*primary) {
        if (diff_is_older_then(now, &player->timers.since_last_weapon_input, cooldown)) {
            if (--player->weapon_clip == 0) {
                *secondary = 0;
                *primary   = 0;
                if (profile_is_075()) {
                    legacy_send_weapon_input(server, player, 0);
                }
            }
            player->reloading = 0;
        }
    }

    movement_t* mv = &player->movement;
    if (player->item == TOOL_GUN && _same_aim(mv)) {
        _warn_no_recoil(server, player);
    }
    mv->previous_orientation = mv->forward_orientation;
}

/* A trigger pull while reloading aborts the reload. Returns non-zero when the
 * input is then fully handled. Shotguns load shell by shell, so interrupting
 * them keeps what was loaded and the shot proceeds. */
static int _interrupt_reload(server_t* server, player_t* player)
{
    if (!player->reloading) {
        return 0;
    }
    player->reloading = 0;
    if (player->weapon == WEAPON_SHOTGUN) {
        return 0;
    }
    player->next_shot_invalid = 1;
    player->primary_fire      = 0;
    if (profile_is_075()) {
        legacy_send_weapon_reload(server, player, 0);
    }
    return 1;
}

void game_player_fire_input(server_t* server, player_t* player, uint8_t buttons)
{
    if (player->state != STATE_READY) {
        return;
    }

    /* a sprinting player cannot hold buttons; the cleared state is still
       published so observers see the firing end */
    if (player->sprinting) {
        buttons = 0;
    }
    uint8_t primary        = buttons & 0x01;
    uint8_t secondary      = (buttons & 0x02) >> 1;
    player->primary_fire   = primary;
    player->secondary_fire = secondary;

    if (mount_mounted(player)) {
        return;
    }

    if (profile_is_075()) {
        legacy_send_weapon_input(server, player, buttons);
    }

    if (_interrupt_reload(server, player)) {
        return;
    }

    const uint64_t now = get_nanos();

    if (secondary) {
        if (player->item == TOOL_BLOCK) {
            player->locAtClick = player->movement.position;
            return;
        }
        if (player->item == TOOL_SPADE) {
            player->timers.since_possible_spade_nade = now;
            return;
        }
    }

    int gun_ready = player->weapon_clip > 0 && player->item == TOOL_GUN && player->weapon != GAME_WEAPON_ROCKET;
    if (gun_ready) {
        _gun_trigger(server, player, &primary, &secondary, now);
        player->primary_fire   = primary;
        player->secondary_fire = secondary;
    }
}

void receive_weapon_input(server_t* server, player_t* player, stream_t* data)
{
    uint8_t claimed_id = stream_read_u8(data);
    uint8_t pressed    = stream_read_u8(data);
    if (claimed_id != player->id) {
        LOG_WARNING("Player %s (#%hhu) sent weapon input with id #%hhu", player->name, player->id, claimed_id);
    }
    game_player_fire_input(server, player, pressed);
}
