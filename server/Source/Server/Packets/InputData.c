/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */
#include <Server/GameApi.h>
#include <Server/Legacy/Wire075.h>
#include <Server/Packets/Packets.h>
#include <Server/Profile.h>
#include <Server/Server.h>
#include <Util/Log.h>

/* Key bits in the input byte, lowest first. */
enum {
    KEYBIT_FORWARD = 0,
    KEYBIT_BACK,
    KEYBIT_LEFT,
    KEYBIT_RIGHT,
    KEYBIT_JUMP,
    KEYBIT_CROUCH,
    KEYBIT_SNEAK,
    KEYBIT_SPRINT
};

#define KEY_DOWN(mask, bit) (((mask) >> (bit)) & 1)

static void _apply_keys(player_t* pl, uint8_t mask)
{
    pl->input          = mask;
    pl->move_forward   = KEY_DOWN(mask, KEYBIT_FORWARD);
    pl->move_backwards = KEY_DOWN(mask, KEYBIT_BACK);
    pl->move_left      = KEY_DOWN(mask, KEYBIT_LEFT);
    pl->move_right     = KEY_DOWN(mask, KEYBIT_RIGHT);
    pl->jumping        = KEY_DOWN(mask, KEYBIT_JUMP);
    pl->crouching      = KEY_DOWN(mask, KEYBIT_CROUCH);
    pl->sneaking       = KEY_DOWN(mask, KEYBIT_SNEAK);
    pl->sprinting      = KEY_DOWN(mask, KEYBIT_SPRINT);
}

void game_player_move_input(server_t* server, player_t* player, uint8_t keys)
{
    if (player->state != STATE_READY) {
        return;
    }

    _apply_keys(player, keys);

    /* a jump key held while off the ground does nothing */
    if (player->airborne) {
        player->jumping = 0;
    }

    int legacy = profile_is_075();

    /* sprinting should end any scoping, but some clients never say so */
    if (player->sprinting && player->secondary_fire) {
        player->secondary_fire = 0;
        if (legacy) {
            legacy_send_weapon_input(server, player, 0);
        }
    }

    if (legacy) {
        legacy_send_input_data(server, player);
    }
}

/* Unlike most packets this one is dropped when the id is not the sender's. */
void receive_input_data(server_t* server, player_t* player, stream_t* data)
{
    uint8_t claimed_id = stream_read_u8(data);
    uint8_t key_mask   = stream_read_u8(data);

    if (claimed_id == player->id) {
        game_player_move_input(server, player, key_mask);
        return;
    }
    LOG_WARNING("Player %s (#%hhu) sent input with id #%hhu, ignored", player->name, player->id, claimed_id);
}
