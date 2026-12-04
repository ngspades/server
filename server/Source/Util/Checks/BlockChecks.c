/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#include <Server/Classes.h>
#include <Server/MapStore.h>
#include <Server/Staff.h>
#include <Util/Checks/BlockChecks.h>
#include <Util/Checks/PositionChecks.h>
#include <Util/Checks/TimeChecks.h>
#include <Util/Enums.h>
#include <Util/Weapon.h>
#include <classes/classes.h>

/* client packets can show up a few milliseconds ahead of schedule */
#define EARLY_SLACK (NANO_IN_MILLI * 5)

/* the bottom two layers of the map can never take a block */
#define UNBUILDABLE_FLOOR_LAYERS 2

uint8_t is_block_placable(server_t* server, vector3i_t pos)
{
    if (pos.z + UNBUILDABLE_FLOOR_LAYERS >= server->s_map.map.size_z) {
        return 0;
    }
    /* a block needs a solid face-neighbour to hang on */
    for (int axis = 0; axis < 3; ++axis) {
        for (int step = -1; step <= 1; step += 2) {
            int probe[3] = {pos.x, pos.y, pos.z};
            probe[axis] += step;
            if (valid_pos_3i(server, probe[0], probe[1], probe[2]) &&
                map_solid(&server->s_map.map, probe[0], probe[1], probe[2])) {
                return 1;
            }
        }
    }
    return 0;
}

/* minimum gap between two shots of whatever the player holds; 0 = no limit */
static uint64_t shot_gap(player_t* player)
{
    uint64_t gap = 0;
    if (player->weapon == WEAPON_SHOTGUN) {
        gap = SHOTGUN_DELAY;
    } else if (player->weapon == WEAPON_SMG) {
        gap = SMG_DELAY;
    } else if (player->weapon == WEAPON_RIFLE) {
        gap = weapon_is_sniper(player) ? (uint64_t) NANO_IN_MILLI * GAME_SNIPER_DELAY_MS : RIFLE_DELAY;
    }
    return gap;
}

/* what one kind of block action is measured against */
typedef struct {
    uint64_t  gap;      /* required spacing between two such actions */
    uint64_t* own;      /* clock of this kind of action (gets refreshed) */
    uint64_t  rival_a;  /* clocks of the two other kinds */
    uint64_t  rival_b;
} action_clocks_t;

static int clocks_for(server_t* server, player_t* player, uint8_t kind, action_clocks_t* out)
{
    switch (kind) {
        case BLOCKACTION_BUILD:
            *out = (action_clocks_t){BLOCK_DELAY,
                                     &player->timers.since_last_block_plac,
                                     player->timers.since_last_block_dest,
                                     player->timers.since_last_3block_dest};
            return 1;
        case BLOCKACTION_DESTROY_ONE:
            *out = (action_clocks_t){SPADE_DELAY,
                                     &player->timers.since_last_block_dest,
                                     player->timers.since_last_3block_dest,
                                     player->timers.since_last_block_plac};
            return 1;
        case BLOCKACTION_DESTROY_THREE:
            *out = (action_clocks_t){classes_dig_delay(server, player),
                                     &player->timers.since_last_3block_dest,
                                     player->timers.since_last_block_dest,
                                     player->timers.since_last_block_plac};
            return 1;
        default:
            return 0;
    }
}

uint8_t block_action_delay_check(
    server_t* server, player_t* player, uint64_t time_now, uint8_t action_type, uint8_t ignore_weapon)
{
    if (!ignore_weapon) {
        uint64_t gap = shot_gap(player);
        if (gap != 0 &&
            !diff_is_older_then_dont_update(time_now, player->timers.since_last_block_dest_with_gun, gap - EARLY_SLACK)) {
            send_message_to_staff(server,
                                  "Player %s (#%hhu) tried to switch tools and destroy blocks faster then allowed",
                                  player->name,
                                  player->id);
            return 0;
        }
    }

    action_clocks_t c;
    if (clocks_for(server, player, action_type, &c)) {
        uint64_t threshold = c.gap - EARLY_SLACK;
        if (diff_is_older_then(time_now, c.own, threshold) &&
            diff_is_older_then_dont_update(time_now, c.rival_a, threshold) &&
            diff_is_older_then_dont_update(time_now, c.rival_b, threshold)) {
            return 1;
        }
    }

    send_message_to_staff(server, "Player %s (#%hhu) probably has speed destroy hack", player->name, player->id);
    return 0;
}
