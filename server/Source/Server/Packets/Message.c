/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */
#include <Server/Commands/Commands.h>
#include <Server/Flood.h>
#include <Server/GameApi.h>
#include <Server/Legacy/Wire075.h>
#include <Server/Packets/ReceivePackets.h>
#include <Server/Plugins.h>
#include <Server/Profile.h>
#include <Server/Proto10/World.h>
#include <Server/Server.h>
#include <Server/Staff.h>
#include <Util/Alloc.h>
#include <Util/Checks/PlayerChecks.h>
#include <Util/Checks/TimeChecks.h>
#include <Util/Log.h>
#include <Util/Nanos.h>
#include <Util/Notice.h>
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <uthash/uthash.h>

#define CHAT_MAX_LEN  2048
#define CHAT_GAP_NS   (400 * NANO_IN_MILLI)
#define CHAT_REWRITE  512

/* Control bytes 0x09-0x1F and 0x7F are refused; everything else (the CP437
 * high half included) passes. */
static int _chat_byte_ok(unsigned char c)
{
    return !((c >= 0x09 && c <= 0x1F) || c == 0x7F);
}

static int _chat_text_ok(const char* text)
{
    for (const unsigned char* p = (const unsigned char*) text; *p; p++) {
        if (!_chat_byte_ok(*p)) {
            return 0;
        }
    }
    return 1;
}

static const char* _channel_name(int channel)
{
    switch (channel) {
        case 0:  return "Global";
        case 1:  return "Team";
        default: return "System";
    }
}

void game_player_chat(server_t* server, player_t* player, int meant_for, const char* message)
{
    if (server->protocol.num_players == 0) {
        return;
    }
    if (!flood_take(server, player, FLOOD_CHAT)) {
        return;
    }

    uint64_t now = get_nanos();
    if (!diff_is_older_then(now, &player->timers.since_last_message, CHAT_GAP_NS) && player->permissions <= 1) {
        send_server_notice_kind(player, NOTICE_WARNING,
                                "WARNING: You sent last message too fast and thus was not sent out to players");
        return;
    }

    if (!_chat_text_ok(message)) {
        send_server_notice_kind(player, NOTICE_WARNING,
                                "WARNING: The message you sent contained unreadable characters and thus was ignored");
        LOG_WARNING("Player %s (#%hhu) sent a message with unreadable characters", player->name, player->id);
        return;
    }

    LOG_INFO("Player %s (#%hhu) (%s) said: %s", player->name, player->id, _channel_name(meant_for), message);

    if (message[0] == '/') {
        command_handle(server, player, (char*) message, 0);
        return;
    }
    if (player->muted) {
        return;
    }

    char text[CHAT_REWRITE];
    strncpy(text, message, sizeof text - 1);
    text[sizeof text - 1] = '\0';

    /* a plugin may rewrite (and lengthen) the text, or swallow it */
    if (!plugins_on_chat(server, player, text, sizeof text, meant_for == 1)) {
        return;
    }
    if (profile_is_075()) {
        legacy_send_chat(server, player, (uint8_t) meant_for, text);
    } else {
        proto10_world_chat(server, player, (uint8_t) meant_for, text);
    }
}

/* [sender id][channel][text...]; a missing terminator is supplied here. */
void receive_handle_send_message(server_t* server, player_t* player, stream_t* data)
{
    uint8_t sender  = stream_read_u8(data);
    int     channel = stream_read_u8(data);

    uint32_t len = stream_left(data);
    if (len > CHAT_MAX_LEN) {
        len = CHAT_MAX_LEN;
    }
    char* text = ng_calloc(len + 1, 1);
    stream_read_array(data, text, len);
    text[len] = '\0';

    if (sender != player->id) {
        LOG_WARNING("Player %s (#%hhu) sent a chat message with id #%hhu", player->name, player->id, sender);
    }
    game_player_chat(server, player, channel, text);
    free(text);
}
