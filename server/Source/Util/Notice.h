/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#ifndef NOTICE_H
#define NOTICE_H

#include <Server/Net/Conn.h>
#include <Server/Structs/ServerStruct.h>

/* Kinds of server notice. The values are the chat types of the 0.75
 * "Message Types" extension: clients that did not agree to it get a plain
 * system line, and protocol 1.0 has a single kind. */
typedef enum {
    NOTICE_SYSTEM  = 2,
    NOTICE_BIG     = 3, /* big text in the middle of the screen */
    NOTICE_INFO    = 4,
    NOTICE_WARNING = 5,
    NOTICE_ERROR   = 6,
} notice_kind_t;

/* printf-style. With `console` set the text goes to the server log (and the
 * capture buffer) instead of to the player. */
void send_server_notice(player_t* player, uint8_t console, const char* message, ...);
void broadcast_server_notice(server_t* server, uint8_t console, const char* message, ...);
void send_server_notice_kind(player_t* player, notice_kind_t kind, const char* message, ...);
void broadcast_server_notice_kind(server_t* server, uint8_t console, notice_kind_t kind, const char* message, ...);

/* While `buf` is not NULL, everything printed for the console is also
 * appended to it (the caller starts it as an empty string). NULL stops. */
void notice_capture(char* buf, size_t size);

/* Closes a player's connection with a REASON_* code. A 0.75 client that
 * agreed to the Kick Reason extension is first told why in words; the text may
 * be NULL. A CONN_CLOSE becomes CONN_CLOSE_LATER when words went out. */
void notice_kick(player_t* player, uint32_t reason, conn_close_t how, const char* text, ...)
    __attribute__((format(printf, 4, 5)));

#endif
