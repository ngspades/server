/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */
#include <Server/Packets/ReceivePackets.h>
#include <Server/Server.h>
#include <Util/Notice.h>
#include <stdio.h>
#include <string.h>

/* Is the (major, minor, revision) triple one of the accepted builds for this client? */
static int _build_supported(char client, int major, int minor, int rev)
{
    if (major != 0 || minor != 1) {
        return client != 'o' && client != 'B';
    }
    switch (client) {
        case 'o':
            return rev == 3 || rev == 5;
        case 'B':
            return rev == 5;
        default:
            return 1;
    }
}

/* [client letter][major][minor][revision][operating system text...] */
void receive_version_response(server_t* server, player_t* player, stream_t* data)
{
    (void) server;

    player->client           = (char) stream_read_u8(data);
    player->version_major    = stream_read_u8(data);
    player->version_minor    = stream_read_u8(data);
    player->version_revision = stream_read_u8(data);

    uint32_t remaining = stream_left(data);
    if (remaining >= sizeof player->os_info) {
        snprintf(player->os_info, 8, "Unknown");
    } else {
        stream_read_array(data, player->os_info, remaining);
        player->os_info[remaining] = '\0';
    }

    if (_build_supported(player->client, player->version_major, player->version_minor, player->version_revision)) {
        return;
    }
    const char* product = player->client == 'o' ? "OpenSpades" : "BetterSpades";
    notice_kick(player, REASON_KICKED, CONN_CLOSE, "This version of %s is not supported here", product);
}
