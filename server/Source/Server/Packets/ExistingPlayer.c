/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */
#include <Server/EventLog.h>
#include <Server/GameApi.h>
#include <Server/Gamemodes/Gamemode.h>
#include <Server/Names.h>
#include <Server/Packets/Packets.h>
#include <Server/Packets/ReceivePackets.h>
#include <Server/ParseConvert.h>
#include <Server/Player.h>
#include <Server/Plugins.h>
#include <Server/Server.h>
#include <Server/Structs/PlayerStruct.h>
#include <Util/Alloc.h>
#include <Util/Checks/PlayerChecks.h>
#include <Util/Enums.h>
#include <Util/Log.h>
#include <Util/Notice.h>
#include <Util/Weapon.h>
#include <ctype.h>
#include <string.h>
#include <uthash/utlist.h>

/* Team ids a player may legitimately hold. */
static int _known_team(uint8_t t)
{
    switch (t) {
        case TEAM_A:
        case TEAM_B:
        case TEAM_SPECTATOR:
            return 1;
        default:
            return 0;
    }
}

static int _is_fighting_team(uint8_t t)
{
    return t == TEAM_A || t == TEAM_B;
}

static uint8_t _opposite(uint8_t team)
{
    return team == TEAM_A ? TEAM_B : TEAM_A;
}

static void _count_leave(server_t* server, uint8_t team)
{
    if (team == TEAM_SPECTATOR) {
        return;
    }
    uint8_t* slot = &server->protocol.num_team_users[team];
    if (*slot > 0) {
        (*slot)--;
    }
}

static void _count_join(server_t* server, uint8_t team)
{
    if (team == TEAM_SPECTATOR) {
        return;
    }
    server->protocol.num_team_users[team]++;
}

static void _welcome(server_t* server, player_t* player, int name_replaced)
{
    string_node_t* node;
    DL_FOREACH(server->welcome_messages, node)
    {
        send_server_notice(player, 0, "%s", node->string);
    }
    if (!name_replaced) {
        return;
    }
    send_server_notice(player, 0,
                       "Your name was empty, had # in front, had unreadable characters or contained something "
                       "nasty, so it was set to %s",
                       player->name);
}

/* Let the active game mode override the requested team. */
static void _mode_placement(server_t* server, player_t* player)
{
    uint8_t asked  = player->team;
    uint8_t result = asked;
    if (!gamemode_join_team(server, player, asked, &result)) {
        return;
    }
    if (!_known_team(result)) {
        result = TEAM_SPECTATOR;
    }
    if (result == asked) {
        return;
    }
    evt_log(player, "team", "join_mode requested=%u chosen=%u", (unsigned) asked, (unsigned) result);
    player->team = result;
}

/* If the requested team has no room, try its rival and finally the spectators. */
static void _fallback_when_full(server_t* server, player_t* player)
{
    uint8_t asked = player->team;
    if (!_is_fighting_team(asked) || gamemode_team_admit(server, asked)) {
        return;
    }
    uint8_t rival  = _opposite(asked);
    uint8_t target = TEAM_SPECTATOR;
    if (gamemode_team_admit(server, rival)) {
        target = rival;
    }
    int limit = gamemode_team_max(server);
    evt_log(player, "team", "refused why=full requested=%u chosen=%u max=%d", (unsigned) asked, (unsigned) target,
            limit);
    send_server_notice(player, 0, "That team is full: %d players at most.", limit);
    player->team = target;
}

/* Plugins get the last word on placement; a veto means spectator. */
static void _plugin_placement(server_t* server, player_t* player)
{
    uint8_t verdict = player->team;
    if (!plugins_on_join(server, player, &verdict)) {
        verdict = TEAM_SPECTATOR;
    }
    if (verdict == player->team) {
        return;
    }
    _count_leave(server, player->team);
    _count_join(server, verdict);
    player->team = verdict;
}

static void _announce_join(server_t* server, player_t* player)
{
    char address[64];
    char label[16];
    player_address(player, address, sizeof address);
    team_id_to_str(server, label, player->team);
    LOG_INFO("Player %s (%s, #%hhu) joined %s", player->name, address, player->id, label);
}

void game_player_join(server_t* server, player_t* player, uint8_t team, uint8_t weapon, uint8_t tool,
                      uint32_t kills, const char* raw_name)
{
    /* joining is a one-time step: anyone already on a side is ignored */
    if (player->team != TEAM_SPECTATOR) {
        return;
    }

    player->weapon = weapon;
    player->item   = tool;
    player->kills  = kills;
    if (_known_team(team)) {
        player->team = team;
    } else {
        player->team = TEAM_SPECTATOR;
        LOG_WARNING("Player %s (#%hhu) sent invalid team. Switching them to Spectator", player->name, player->id);
    }

    _mode_placement(server, player);
    _fallback_when_full(server, player);
    _count_join(server, player->team);

    player->ups = 60;

    uint8_t name_replaced = names_apply(server, player, raw_name, player->name, PLAYER_NAME_STRLEN + 1);

    _plugin_placement(server, player);

    set_default_player_ammo(player);
    player->state = STATE_SPAWNING;

    _announce_join(server, player);

    if (player->welcome_sent != 0) {
        return;
    }
    _welcome(server, player, name_replaced);
    player->welcome_sent = 1;
}

/* Name bytes fill whatever is left of the packet, truncated to the field size. */
static void _read_name(player_t* player, stream_t* data, char* out)
{
    uint32_t avail = stream_left(data);
    uint32_t take  = avail;
    if (avail > PLAYER_NAME_STRLEN) {
        LOG_WARNING("Name of player %hhu is too long. Cutting", player->id);
        take = PLAYER_NAME_STRLEN;
    }
    stream_read_array(data, out, take);
    out[PLAYER_NAME_STRLEN] = '\0';
}

/* 0.75 ExistingPlayer: [dummy id][team][weapon][tool][u32 kills][rgb][name...] */
void receive_existing_player(server_t* server, player_t* player, stream_t* data)
{
    char name[PLAYER_NAME_STRLEN + 1] = {0};

    stream_skip(data, 1);
    uint8_t  side  = stream_read_u8(data);
    uint8_t  gun   = stream_read_u8(data);
    uint8_t  held  = stream_read_u8(data);
    uint32_t score = stream_read_u32(data);
    (void) stream_read_color_rgb(data);
    _read_name(player, data, name);

    game_player_join(server, player, side, gun, held, score, name);
}
