/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */
#include <Server/EventLog.h>
#include <Server/GameApi.h>
#include <Server/Gamemodes/Gamemode.h>
#include <Server/Legacy/Wire075.h>
#include <Server/Packets/Packets.h>
#include <Server/Plugins.h>
#include <Server/Profile.h>
#include <Server/Server.h>
#include <Util/Enums.h>
#include <Util/Log.h>
#include <Util/Nanos.h>
#include <classes/classes.h>

/* Shots are accepted slightly before the client's own clock says the gun is up. */
#define RAISE_SLACK_NS (150ULL * NANO_IN_MILLI)

uint8_t player_gun_raised(player_t* player, uint64_t now)
{
    if (profile_is_075() || player->item_at == 0) {
        return 1;
    }
    const uint64_t since_switch = now - player->item_at;
    const uint64_t raise_time   = (uint64_t) GAME_WEAPON_RAISE_MS * NANO_IN_MILLI;
    if (since_switch + RAISE_SLACK_NS < raise_time) {
        evt_log(player, "shot_refused", "why=raise ms=%llu", (unsigned long long) (since_switch / NANO_IN_MILLI));
        return 0;
    }
    return 1;
}

/* Does the mode's rule mask forbid this tool? */
static int _tool_forbidden(unsigned rules, uint8_t tool)
{
    static const struct {
        uint8_t  tool;
        unsigned flag;
    } table[] = {
        {TOOL_GUN, GM_RULE_NO_GUN},
        {TOOL_GRENADE, GM_RULE_NO_GRENADE},
        {TOOL_BLOCK, GM_RULE_NO_BLOCK},
    };
    for (size_t i = 0; i < sizeof table / sizeof table[0]; i++) {
        if (table[i].tool == tool && (rules & table[i].flag)) {
            return 1;
        }
    }
    return 0;
}

static void _cancel_reload(server_t* server, player_t* player)
{
    if (!player->reloading || player->item != TOOL_GUN) {
        return;
    }
    player->reloading = 0;
    if (profile_is_075()) {
        legacy_send_weapon_reload(server, player, 0);
    }
}

void game_player_set_tool(server_t* server, player_t* player, uint8_t tool)
{
    if (tool == player->item) {
        return;
    }
    if (_tool_forbidden(gamemode_player_rules(server, player), tool)) {
        evt_log(player, "tool_refused", "tool=%u why=mode", (unsigned) tool);
        return;
    }
    if (!plugins_on_tool(server, player, tool)) {
        evt_log(player, "tool_refused", "tool=%u why=plugin", (unsigned) tool);
        return;
    }

    /* switching away from the gun interrupts reloading */
    _cancel_reload(server, player);

    player->item_at = get_nanos();
    player->item    = tool;
    if (profile_is_075()) {
        legacy_send_set_tool(server, player, tool);
    }
}

void receive_set_tool(server_t* server, player_t* player, stream_t* data)
{
    uint8_t claimed = stream_read_u8(data);
    uint8_t wanted  = stream_read_u8(data);
    if (claimed != player->id) {
        LOG_WARNING("Player %s (#%hhu) sent a tool change with id #%hhu", player->name, player->id, claimed);
    }
    game_player_set_tool(server, player, wanted);
}
