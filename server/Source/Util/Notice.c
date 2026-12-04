/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#include <Server/Legacy/Ext075.h>
#include <Server/Legacy/Wire075.h>
#include <Server/Net/Conn.h>
#include <Server/Profile.h>
#include <Server/Proto10/World.h>
#include <Server/Structs/ServerStruct.h>
#include <Util/Checks/PlayerChecks.h>
#include <Util/Log.h>
#include <Util/Notice.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

enum {
    NOTICE_TEXT_MAX = 1024,
    KICK_TEXT_MAX   = 256,
};

/* Optional sink that mirrors every console line into a caller-owned buffer. */
static struct {
    char*  buf;
    size_t cap;
} mirror = {NULL, 0};

void notice_capture(char* buf, size_t size)
{
    mirror.buf = buf;
    mirror.cap = size;
}

static void mirror_append(const char* text)
{
    if (mirror.buf == NULL) {
        return;
    }
    const size_t filled = strlen(mirror.buf);
    if (filled < mirror.cap) {
        snprintf(mirror.buf + filled, mirror.cap - filled, "%s\n", text);
    }
}

static void console_line(const char* text)
{
    LOG_INFO("%s", text);
    mirror_append(text);
}

static int player_unreachable(const player_t* player)
{
    return player == NULL || player->conn == NULL;
}

static void render(char* out, size_t cap, const char* fmt, va_list ap)
{
    vsnprintf(out, cap, fmt, ap);
}

static void deliver(player_t* player, uint8_t console, notice_kind_t kind, const char* text)
{
    if (console) {
        console_line(text);
        return;
    }
    if (!profile_is_075()) {
        proto10_world_notice(player, text);
        return;
    }
    legacy_send_notice(player, (uint8_t) kind, text);
}

static void deliver_all(server_t* server, uint8_t console, notice_kind_t kind, const char* text)
{
    if (console) {
        console_line(text);
    }
    if (!profile_is_075()) {
        proto10_world_broadcast_notice(server, text);
        return;
    }
    legacy_broadcast_notice(server, (uint8_t) kind, text);
}

void send_server_notice(player_t* player, uint8_t console, const char* message, ...)
{
    /* console output needs no player; staff messages are logged that way */
    if (!console && player_unreachable(player)) {
        return;
    }
    char    line[NOTICE_TEXT_MAX];
    va_list ap;
    va_start(ap, message);
    render(line, sizeof line, message, ap);
    va_end(ap);
    deliver(player, console, NOTICE_SYSTEM, line);
}

void send_server_notice_kind(player_t* player, notice_kind_t kind, const char* message, ...)
{
    if (player_unreachable(player)) {
        return;
    }
    char    line[NOTICE_TEXT_MAX];
    va_list ap;
    va_start(ap, message);
    render(line, sizeof line, message, ap);
    va_end(ap);
    deliver(player, 0, kind, line);
}

void broadcast_server_notice(server_t* server, uint8_t console, const char* message, ...)
{
    char    line[NOTICE_TEXT_MAX];
    va_list ap;
    va_start(ap, message);
    render(line, sizeof line, message, ap);
    va_end(ap);
    deliver_all(server, console, NOTICE_SYSTEM, line);
}

void broadcast_server_notice_kind(server_t* server, uint8_t console, notice_kind_t kind, const char* message, ...)
{
    char    line[NOTICE_TEXT_MAX];
    va_list ap;
    va_start(ap, message);
    render(line, sizeof line, message, ap);
    va_end(ap);
    deliver_all(server, console, kind, line);
}

void notice_kick(player_t* player, uint32_t reason, conn_close_t how, const char* text, ...)
{
    if (player_unreachable(player)) {
        return;
    }
    if (text != NULL && profile_is_075()) {
        char    explanation[KICK_TEXT_MAX];
        va_list ap;
        va_start(ap, text);
        render(explanation, sizeof explanation, text, ap);
        va_end(ap);
        /* a graceful ENet disconnect would discard the reason packet still in the queue */
        const int sent = ext075_kick_reason(player, explanation);
        if (sent && how == CONN_CLOSE) {
            how = CONN_CLOSE_LATER;
        }
    }
    conn_disconnect(player->conn, reason, how);
}
