/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */
#include <Server/Staff.h>

#include <Server/Commands/Commands.h>
#include <Server/Structs/ServerStruct.h>
#include <Util/Checks/PlayerChecks.h>
#include <Util/Notice.h>
#include <stdarg.h>
#include <stdio.h>

/* Any role bit except bit 0 ("trusted") makes a player staff. */
uint8_t is_staff(server_t* server, player_t* player)
{
    return player_has_permission(server, player, 0, 0xFFFFFFFEu) ? 1 : 0;
}

void send_message_to_staff(server_t* server, const char* format, ...)
{
    char    text[1024];
    va_list args;
    va_start(args, format);
    vsnprintf(text, sizeof text, format, args);
    va_end(args);

    /* a NULL player only logs the message */
    send_server_notice(NULL, 1, text);

    player_t *p, *tmp;
    HASH_ITER(hh, server->players, p, tmp)
    {
        if (is_past_join_screen(p) && is_staff(server, p)) {
            send_server_notice(p, 0, text);
        }
    }
}
