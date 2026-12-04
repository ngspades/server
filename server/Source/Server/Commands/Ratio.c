/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#include <Server/ParseConvert.h>
#include <Server/Server.h>
#include <Util/Checks/PlayerChecks.h>
#include <Util/Notice.h>
#include <math.h>
#include <uthash/uthash.h>

/* kills divided by deaths, deaths counting as at least one */
static float kill_death_ratio(const player_t* subject)
{
    float divisor = (float) subject->deaths;
    if (!(divisor > 1.0f)) {
        divisor = 1.0f;
    }
    return (float) subject->kills / divisor;
}

static void report_ratio(command_args_t arguments, const player_t* subject)
{
    send_server_notice(arguments.player,
                       arguments.console,
                       "%s has kill to death ratio of: %f (Kills: %d, Deaths: %d)",
                       subject->name,
                       kill_death_ratio(subject),
                       subject->kills,
                       subject->deaths);
}

/* ratio of a player picked by "#id"; unknown ids get a notice */
static void report_ratio_of_id(server_t* server, command_args_t arguments, uint8_t wanted)
{
    player_t* hit = NULL;
    HASH_FIND(hh, server->players, &wanted, sizeof(uint8_t), hit);
    if (hit == NULL) {
        send_server_notice(arguments.player, arguments.console, "ID not in range or player doesnt exist");
        return;
    }
    if (is_past_join_screen(hit)) {
        report_ratio(arguments, hit);
    }
}

/* /ratio [#id] */
void cmd_ratio(void* p_server, command_args_t arguments)
{
    server_t* server = (server_t*) p_server;
    uint8_t   wanted = 0;

    int has_target = arguments.argc == 2 && parse_player(arguments.argv[1], &wanted, NULL);
    if (has_target) {
        report_ratio_of_id(server, arguments, wanted);
    } else if (arguments.console) {
        send_server_notice(arguments.player,
                           arguments.console,
                           "You cannot use this command from console without argument");
    } else {
        report_ratio(arguments, arguments.player);
    }
}
