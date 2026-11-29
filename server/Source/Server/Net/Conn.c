// Copyright (c) 2026 ngspades contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include <Server/Net/Conn.h>
#include <Server/Structs/PlayerStruct.h>
#include <Server/Net/EnetConn.h>
#include <Server/Proto10/NetStats.h>
#include <ngnet/ngnet.h>
#include <stdio.h>
#include <string.h>

int conn_send_reliable(conn_t* conn, const uint8_t* data, size_t len)
{
    if (conn_send(conn, 0, data, len, 1) != 0) {
        return -1;
    }
    proto10_netstats_add(data, len);
    return 0;
}

int conn_count_from(uint32_t key, const conn_t* except)
{
    return conn_enet_count_from(key, except) + ngnet_server_count_from(key, except);
}

const char* conn_player_prefix(const struct player* player, char* out, size_t size)
{
    if (player == NULL || player->conn == NULL || player->conn->family != 6) {
        return NULL;
    }
    return conn_ipv6_prefix(player->conn->address, out, size) ? out : NULL;
}
