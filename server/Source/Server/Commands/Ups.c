/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#include <Server/ParseConvert.h>
#include <Server/Server.h>
#include <Util/Log.h>
#include <Util/Notice.h>

/* accepted window for a requested update rate */
enum { UPS_FLOOR = 10, UPS_CEILING = 300 };

static int ups_acceptable(float rate)
{
    if (!(rate >= (float) UPS_FLOOR)) { /* also catches NaN */
        return 0;
    }
    return rate <= (float) UPS_CEILING;
}

/* /ups <n>: set how often the sender wants world updates */
void cmd_ups(void* p_server, command_args_t arguments)
{
    (void) p_server;
    if (arguments.console) {
        LOG_INFO("You cannot use this command from console");
        return;
    }
    if (arguments.argc != 2) {
        return;
    }
    float requested = 0;
    /* garbage leaves the 0 in place, which the window check then rejects */
    parse_float(arguments.argv[1], &requested, NULL);

    if (!ups_acceptable(requested)) {
        send_server_notice(arguments.player,
                           arguments.console,
                           "Changing UPS failed. Please select value between 1 and 300");
        return;
    }
    arguments.player->ups = requested;
    send_server_notice(arguments.player, arguments.console, "UPS changed to %.2f successfully", requested);
}
