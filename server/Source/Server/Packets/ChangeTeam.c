/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */
#include <Server/EventLog.h>
#include <Server/GameApi.h>
#include <Server/Gamemodes/Gamemode.h>
#include <Server/Packets/Packets.h>
#include <Server/Packets/ReceivePackets.h>
#include <Server/Plugins.h>
#include <Server/Proto10/Bridge.h>
#include <Server/Proto10/Mount.h>
#include <Server/Server.h>
#include <Util/Log.h>
#include <Util/Notice.h>

static int _valid_side(uint8_t t)
{
    return t == TEAM_A || t == TEAM_B || t == TEAM_SPECTATOR;
}

static int _is_combat_side(uint8_t t)
{
    return t == TEAM_A || t == TEAM_B;
}

/* Asks the mode where the player should go. Returns 0 when the mode vetoes the
 * move (it answered with the current or an unknown side); otherwise *target
 * holds the side to use, which is the request itself if the mode stayed silent. */
static int _mode_target(server_t* server, player_t* player, uint8_t wanted, uint8_t* target)
{
    *target = wanted;
    if (!gamemode_team_change(server, player, wanted, target)) {
        return 1;
    }
    if (!_valid_side(*target)) {
        *target = player->team;
    }
    return *target != player->team;
}

/* Returns nonzero when the side has no free slot (and tells the player). */
static int _side_is_full(server_t* server, player_t* player, uint8_t side)
{
    if (!_is_combat_side(side) || gamemode_team_admit(server, side)) {
        return 0;
    }
    int cap = gamemode_team_max(server);
    evt_log(player, "team", "refused why=full requested=%u max=%d", (unsigned) side, cap);
    send_server_notice(player, 0, "That team is full: %d players at most.", cap);
    return 1;
}

/* Moves the head-count from one side to another. All 256 slots exist, so the
 * spectator side is tracked the same way as the others. */
static void _move_head_count(server_t* server, uint8_t from, uint8_t to)
{
    uint8_t* counts = server->protocol.num_team_users;
    if (counts[from] != 0) {
        counts[from]--;
    }
    counts[to]++;
}

void game_player_change_team(server_t* server, player_t* player, uint8_t team)
{
    const uint8_t from = player->team;
    if (team == from) {
        return;
    }

    if (!_valid_side(team)) {
        LOG_WARNING("Player %s (#%hhu) sent invalid team. Switching them to Spectator", player->name, player->id);
        team = TEAM_SPECTATOR;
    }

    uint8_t dest;
    if (!_mode_target(server, player, team, &dest)) {
        evt_log(player, "team", "refused why=mode requested=%u", (unsigned) team);
        return;
    }
    team = dest;

    if (!plugins_on_team(server, player, team)) {
        return;
    }
    if (_side_is_full(server, player, team)) {
        return;
    }

    /* the enemy side is derived from the current team, so this goes first */
    if (from != TEAM_SPECTATOR) {
        gamemode_player_out(server, player);
    }

    _move_head_count(server, from, team);
    player->team = team;

    proto10_bridge_light_off(player, "team");
    mount_team_change(server, player);

    if (from == TEAM_SPECTATOR) {
        send_respawn(server, player);
        return;
    }
    send_kill_action_packet(server, player, player, 5, 5, 0);
}

void receive_change_team(server_t* server, player_t* player, stream_t* data)
{
    uint8_t claimed = stream_read_u8(data);
    uint8_t wanted  = stream_read_u8(data);
    if (claimed != player->id) {
        LOG_WARNING("Player %s (#%hhu) sent a team change with id #%hhu", player->name, player->id, claimed);
    }
    game_player_change_team(server, player, wanted);
}
