// Copyright (c) 2026 ngspades contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef SERVER_NET_CONN_H
#define SERVER_NET_CONN_H

/*
 * A client's connection, whatever carries it (docs/web.md phase 1): ENet for
 * the native clients (Net/EnetConn.c), WebRTC DataChannels for the browser
 * (ngnet, driven by Net/Online.c). conn_t is ngnet's (ngnet/conn.h): the game
 * only ever sends through conn_send and hangs up through conn_disconnect, so
 * a transport is one more set of these functions. A player's conn is NULL for
 * a bot, as its ENet peer was.
 *
 * Every transport runs its events on the tick (conn_enet_poll, ngnet_service):
 * a connect, a packet and a close reach the game only through server_conn_*
 * below. conn_t.owner (ngnet's, the program's own) holds the player's id.
 */

#include <stddef.h>
#include <stdint.h>

#include <ngnet/conn.h>

/* the player a connection belongs to: its id, CONN_NO_PLAYER until it owns
   one (a refused connection's disconnect must not reach a player: the mark
   was max_players - 1, a real id, and a NULL peer data read as player 0) */
#define CONN_NO_PLAYER 0xFF
static inline uint8_t conn_player(const conn_t* conn)
{
    return conn->owner == NULL ? (uint8_t) CONN_NO_PLAYER : (uint8_t) ((uintptr_t) conn->owner - 1);
}
static inline void conn_set_player(conn_t* conn, uint8_t id)
{
    conn->owner = id == CONN_NO_PLAYER ? NULL : (void*) ((uintptr_t) id + 1);
}

/* conn_send for the 1.0 senders: reliable on channel 0, counted by the
   network statistics. 0 when it was queued */
int conn_send_reliable(conn_t* conn, const uint8_t* data, size_t len);

struct server;
/* the transport's events, on the tick. connect_data is ENet's (or the
   WebRTC "connect <n>"): the protocol a client asks for */
void server_conn_connect(struct server* server, conn_t* conn, uint32_t connect_data);
void server_conn_receive(struct server* server, conn_t* conn, const uint8_t* data, size_t len);
void server_conn_closed(struct server* server, conn_t* conn);
/* a player (one kept for its grenades too) still points at conn */
int server_conn_in_use(struct server* server, const conn_t* conn);

/* the open connections of every transport whose key is key, except one
   (the connection guard, Server/NetGuard.c). conn_key_of and
   conn_ipv6_prefix (what a ban of an IPv6 player holds: one home has a
   whole /64) are ngnet's, in ngnet/conn.h */
int conn_count_from(uint32_t key, const conn_t* except);
/* the player's /64 into out when it plays over IPv6, else NULL */
struct player;
const char* conn_player_prefix(const struct player* player, char* out, size_t size);

#endif
