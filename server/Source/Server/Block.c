/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

/* The server's ruling on block requests: place one block, dig one block (spade
 * or gun), or dig a column of three (spade). */

#include <Server/Block.h>

#include <Server/BlockHealth.h>
#include <Server/Classes.h>
#include <Server/EventLog.h>
#include <Server/Gamemodes/Gamemode.h>
#include <Server/MapMeta/MapMeta.h>
#include <Server/MapStore.h>
#include <Server/Nodes.h>
#include <Server/Packets/Packets.h>
#include <Server/Plugins.h>
#include <Server/Profile.h>
#include <Server/Proto10/Bridge.h>
#include <Server/Proto10/Mount.h>
#include <Server/Proto10/World.h>
#include <Server/Structs/ServerStruct.h>
#include <Util/Checks/BlockChecks.h>
#include <Util/Checks/PlayerChecks.h>
#include <Util/Checks/PositionChecks.h>
#include <Util/Checks/WeaponChecks.h>
#include <Util/Enums.h>
#include <Util/Nanos.h>
#include <string.h>

/* cells at or below this z are never diggable (water plane and bedrock) */
#define DIG_FLOOR_Z 62
/* hits of one multi-hit shot all arrive within this window */
#define GUN_SHOT_WINDOW (NANO_IN_MILLI * 100)

static void check_around(server_t* server, int x, int y, int z)
{
    vector3i_t here = {x, y, z};
    /* the neighbour list is a shared static array: copy it first */
    vector3i_t around[6];
    memcpy(around, get_neighbours(here), sizeof around);
    for (int i = 0; i < 6; i++) {
        if (around[i].z < DIG_FLOOR_Z) {
            check_node(server, around[i]);
        }
    }
}

static void clear_cell(server_t* server, int x, int y, int z)
{
    map_set_air(&server->s_map.map, x, y, z);
    proto10_world_cell(server, x, y, z, P10_WORLD_CAUSE_PLAYER);
}

static void refund_blocks(server_t* server, player_t* player, int count)
{
    int cap = classes_blocks_max(server, player);
    if (count > 0 && player->blocks < cap) {
        int total = player->blocks + count;
        player->blocks = (uint8_t) (total > cap ? cap : total);
        proto10_bridge_wallet(server, player);
    }
}

static void build_block(server_t* server, player_t* player, uint8_t action_type, vector3i_t cell, uint64_t now)
{
    int X = cell.x, Y = cell.y, Z = cell.z;

    if (gamemode_player_rules(server, player) & GM_RULE_NO_BLOCK) {
        evt_log(player, "block", "action=build accepted=0 why=mode cell=%d,%d,%d", X, Y, Z);
        return;
    }

    int editable = gamemode_cell_editable(server, X, Y, Z);
    int has_any  = player->blocks > 0;
    int rate_ok  = editable && has_any && block_action_delay_check(server, player, now, action_type, 1);
    int place_ok = rate_ok && is_block_placable(server, cell);
    if (!place_ok) {
        const char* why = !editable ? gamemode_cell_why(server, X, Y, Z) : !has_any ? "no-blocks"
                          : rate_ok ? "not-placeable"
                                    : "rate-limited";
        evt_log(player,
                "block",
                "action=build accepted=0 why=%s cell=%d,%d,%d blocks_left=%d bot=%d item=%d",
                why,
                X,
                Y,
                Z,
                (int) player->blocks,
                (int) player->is_bot,
                (int) player->item);
        return;
    }

    if (!plugins_on_build(server, player, X, Y, Z)) {
        return;
    }

    map_set_color(&server->s_map.map, X, Y, Z, player->tool_color.raw);
    proto10_world_cell(server, X, Y, Z, P10_WORLD_CAUSE_PLAYER);
    player->blocks--;
    player->blocks_placed++;
    proto10_bridge_wallet(server, player);
    evt_block(player, "build", X, Y, Z, 1, player->blocks);
    gamemode_terrain_changed(server, 1);
}

/* One gun shot can hit several blocks at once; those must not look like rapid
   fire. Returns 1 when this hit may go ahead. */
static int gun_hit_allowed(server_t* server, player_t* player, uint64_t now)
{
    int per_shot;
    if (!profile_is_075()) {
        per_shot = player->weapon_pellets > 0 ? player->weapon_pellets : 1;
    } else {
        per_shot = classes_gun_breaks(server, player);
    }

    if (per_shot > 1 && player->gun_hits >= 1 && player->gun_hits < per_shot &&
        now - player->timers.since_last_block_dest_with_gun < GUN_SHOT_WINDOW) {
        player->gun_hits++;
        return 1;
    }

    if (!player_gun_raised(player, now)) {
        return 0;
    }
    int ok = profile_is_075() ? block_action_weapon_checks(server, player, now)
                              : block_action_weapon_checks_paced(server, player, now);
    if (!ok) {
        evt_log(player, "block", "action=gun_hit accepted=0 why=rate weapon=%d", (int) player->weapon);
        return 0;
    }
    player->gun_hits = 1;
    return 1;
}

/* Gun hit under protocol 1.0: the block has health. Returns 1 when it broke. */
static int gun_damage_block(server_t* server, player_t* player, vector3i_t cell)
{
    int damage = classes_block_damage(server, player);
    int taken  = block_health_peek(server, cell.x, cell.y, cell.z, damage);
    evt_log(player,
            "block_damage",
            "cell=%d,%d,%d hp=%d damage=%d weapon=%d",
            cell.x,
            cell.y,
            cell.z,
            GAME_BLOCK_BREAK - taken,
            damage,
            (int) player->weapon);
    if (taken >= GAME_BLOCK_BREAK) {
        return 1;
    }
    block_health_hit(server, cell.x, cell.y, cell.z, damage);
    proto10_world_cell(server, cell.x, cell.y, cell.z, P10_WORLD_CAUSE_NONE);
    return 0;
}

static void destroy_one(server_t* server, player_t* player, vector3i_t cell, uint64_t now)
{
    int X = cell.x, Y = cell.y, Z = cell.z;

    if (gamemode_player_rules(server, player) & GM_RULE_NO_DESTROY) {
        evt_log(player, "block", "action=destroy accepted=0 why=mode cell=%d,%d,%d", X, Y, Z);
        return;
    }
    if (map_meta_cell_protected(server, X, Y, Z)) {
        evt_log(player, "block", "action=destroy accepted=0 why=map-protected cell=%d,%d,%d", X, Y, Z);
        return;
    }
    if (Z >= DIG_FLOOR_Z || !gamemode_cell_editable(server, X, Y, Z)) {
        return;
    }

    int with_gun = 0;
    if (player->item == TOOL_SPADE) {
        if (!block_action_delay_check(server, player, now, BLOCKACTION_DESTROY_ONE, 0)) {
            return;
        }
    } else if (player->item == TOOL_GUN) {
        if (!gun_hit_allowed(server, player, now)) {
            return;
        }
        with_gun = 1;
    } else {
        return;
    }

    if (with_gun && !profile_is_075()) {
        if (!gun_damage_block(server, player, cell)) {
            return;
        }
    }

    if (!plugins_on_destroy(server, player, X, Y, Z, with_gun ? "gun" : "spade")) {
        return;
    }

    clear_cell(server, X, Y, Z);
    check_around(server, X, Y, Z);

    if (with_gun) {
        if (classes_gun_breaks(server, player) > 1) {
            evt_log(player, "class", "action=gun_break cell=%d,%d,%d", X, Y, Z);
        }
    } else {
        refund_blocks(server, player, 1);
    }
}

static void destroy_three(server_t* server, player_t* player, vector3i_t cell, uint64_t now)
{
    uint32_t X = (uint32_t) cell.x, Y = (uint32_t) cell.y, Z = (uint32_t) cell.z;

    if (gamemode_player_rules(server, player) & GM_RULE_NO_DESTROY) {
        evt_log(player, "block", "action=destroy3 accepted=0 why=mode cell=%d,%d,%d", cell.x, cell.y, cell.z);
        return;
    }
    if (map_meta_cell_protected(server, X, Y, Z) || map_meta_cell_protected(server, X, Y, Z + 1) ||
        map_meta_cell_protected(server, X, Y, Z - 1)) {
        evt_log(player, "block", "action=destroy3 accepted=0 why=map-protected cell=%d,%d,%d", cell.x, cell.y, cell.z);
        return;
    }
    if (!(gamemode_cell_editable(server, X, Y, Z) && gamemode_cell_editable(server, X, Y, Z + 1) &&
          gamemode_cell_editable(server, X, Y, Z - 1))) {
        return;
    }
    if (!block_action_delay_check(server, player, now, BLOCKACTION_DESTROY_THREE, 1) || player->item == TOOL_GUN) {
        return;
    }
    if (!plugins_on_destroy(server, player, X, Y, Z, "dig")) {
        return;
    }

    map_store_t* map  = &server->s_map.map;
    int          dug  = 0;
    int          wide = classes_dig(server, player) >= 3;

    if (wide) {
        int cleared = 0;
        for (int dx = -1; dx <= 1; dx++) {
            for (int dy = -1; dy <= 1; dy++) {
                for (int dz = -1; dz <= 1; dz++) {
                    if (dx == 0 && dy == 0) {
                        continue;
                    }
                    int x = (int) X + dx, y = (int) Y + dy, z = (int) Z + dz;
                    if (classes_cell_diggable(server, x, y, z)) {
                        clear_cell(server, x, y, z);
                        cleared++;
                    }
                }
            }
        }
        dug += cleared;
        evt_log(player, "class", "action=dig3 cell=%u,%u,%u cleared=%d", X, Y, Z, cleared + 3);
    }

    for (uint32_t z = Z - 1; z <= Z + 1; z++) {
        if (z >= DIG_FLOOR_Z) { /* Z == 0 wraps to a huge value and lands here too */
            continue;
        }
        int was_solid = map_solid(map, (int) X, (int) Y, (int) z);
        clear_cell(server, (int) X, (int) Y, (int) z);
        dug += was_solid;
        if (!wide) {
            check_around(server, (int) X, (int) Y, (int) z);
        }
    }

    if (wide) {
        classes_check_shell(server, (int) X, (int) Y, (int) Z, 1);
    }
    refund_blocks(server, player, dug);
}

void handle_block_action(server_t*  server,
                         player_t*  player,
                         uint8_t    action_type,
                         vector3i_t vector_block,
                         vector3f_t vectorf_block,
                         vector3f_t player_vector,
                         uint32_t   X,
                         uint32_t   Y,
                         uint32_t   Z)
{
    (void) X;
    (void) Y;
    (void) Z;
    uint64_t now = get_nanos();

    /* only a gun reaches farther than 4 blocks */
    if ((distance_in_3d(vectorf_block, player_vector) > 4 && player->item != TOOL_GUN) ||
        !valid_pos_v3i(server, vector_block)) {
        return;
    }
    if (mount_mounted(player)) {
        evt_log(player,
                "block",
                "action=refused why=mounted cell=%d,%d,%d",
                vector_block.x,
                vector_block.y,
                vector_block.z);
        return;
    }

    switch (action_type) {
        case BLOCKACTION_BUILD:
            build_block(server, player, action_type, vector_block, now);
            break;
        case BLOCKACTION_DESTROY_ONE:
            destroy_one(server, player, vector_block, now);
            break;
        case BLOCKACTION_DESTROY_THREE:
            destroy_three(server, player, vector_block, now);
            break;
        default:
            break;
    }
}
