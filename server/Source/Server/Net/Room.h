// Copyright (c) 2026 ngspades contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef SERVER_NET_ROOM_H
#define SERVER_NET_ROOM_H

/*
 * The match's room (--join-code, and SP_JOIN_PASSWORD when it has one): a
 * friend joins by the code alone, with no port forwarded and no server of
 * ours in between. Atyha (common/atyha, github.com/ngspades/atyha) opens
 * the room on public Nostr relays; a friend's offer comes from there, is
 * answered by Net/WebRtc.c as a master's would be, and the answer goes back
 * through the relays. The code alone or the code and the password
 * authenticate the friend (CPace), so the relays learn nothing they could
 * join or tamper with.
 *
 * The log says "Room <code> open" once a relay confirmed the room (the
 * listen server's client reads it, listenserver.c) and "Room <code> closed:
 * <why>" when it could not be opened.
 */

struct server;

void room_start(struct server* server);
/* on the tick: the relays' messages, the friends' offers */
void room_poll(struct server* server);
void room_stop(void);

/* the offers Net/WebRtc.c got from the room carry this prefix in their id */
#define ROOM_OFFER_PREFIX "room:"
/* 1 when the offer id is the room's (its answer goes back there) */
int room_offer(const char* offer_id);
void room_answer(const char* offer_id, const char* sdp);
void room_reject(const char* offer_id, const char* reason);

#endif
