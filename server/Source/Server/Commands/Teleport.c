/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#include <Server/ParseConvert.h>
#include <Server/Server.h>
#include <Util/Checks/PositionChecks.h>
#include <Util/Log.h>
#include <Util/Notice.h>
#include <uthash/uthash.h>

#define BAD_ARGUMENTS "Incorrect amount of arguments or wrong argument type"

/* offsets that keep a teleported body clear of the target block (z points down) */
#define TP_SHIFT_XY 0.5f
#define TP_SHIFT_Z  2.36f

static void move_to_spot(player_t* mover, vector3f_t dest)
{
    vector3f_t* pos = &mover->movement.position;
    pos->x          = dest.x - TP_SHIFT_XY;
    pos->y          = dest.y - TP_SHIFT_XY;
    pos->z          = dest.z - TP_SHIFT_Z;
}

static player_t* lookup(server_t* server, uint8_t wanted)
{
    player_t* result = NULL;
    HASH_FIND(hh, server->players, &wanted, sizeof(uint8_t), result);
    return result;
}

static int console_refused(command_args_t arguments)
{
    if (arguments.console) {
        LOG_INFO("You cannot use this command from console");
    }
    return arguments.console;
}

/* /tp #from #to */
void cmd_tp(void* p_server, command_args_t arguments)
{
    server_t* server = (server_t*) p_server;
    uint8_t   src_id = 0;
    uint8_t   dst_id = 0;

    if (console_refused(arguments)) {
        return;
    }
    int well_formed = arguments.argc == 3 && parse_player(arguments.argv[1], &src_id, NULL) &&
                      parse_player(arguments.argv[2], &dst_id, NULL);
    if (!well_formed) {
        send_server_notice(arguments.player, arguments.console, BAD_ARGUMENTS);
        return;
    }
    player_t* mover       = lookup(server, src_id);
    player_t* destination = lookup(server, dst_id);
    if (mover == NULL || destination == NULL) {
        send_server_notice(arguments.player, arguments.console, "ID not in range or player doesnt exist");
        return;
    }
    if (valid_pos_v3f(server, destination->movement.position)) {
        move_to_spot(mover, destination->movement.position);
    } else {
        send_server_notice(arguments.player, arguments.console, "Player %hhu is at invalid position", dst_id);
    }
}

/* /tpc x y z */
void cmd_tpc(void* p_server, command_args_t arguments)
{
    server_t*  server = (server_t*) p_server;
    vector3f_t dest;

    if (console_refused(arguments)) {
        return;
    }
    if (arguments.argc != 4 || !PARSE_VECTOR3F(arguments, 1, &dest)) {
        send_server_notice(arguments.player, arguments.console, BAD_ARGUMENTS);
    } else if (!valid_pos_v3f(server, dest)) {
        send_server_notice(arguments.player, arguments.console, "Invalid position");
    } else {
        move_to_spot(arguments.player, dest);
    }
}
