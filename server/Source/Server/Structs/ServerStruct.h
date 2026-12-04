/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#pragma once

#include <Server/MapDownload.h>
#include <Server/Structs/EventStruct.h>
#include <Server/Structs/PhysicsStruct.h>
#include <Server/Structs/PlayerStruct.h>
#include <Server/Structs/ProtocolStruct.h>
#include <Server/Structs/TimerStruct.h>
#include <Util/DataStream.h>
#include <Util/Types.h>
#include <enet/enet.h>
#include <flight/flight.h>
#include <mersenne-twister/MT.h>
#include <signal.h>
#include <stddef.h>

typedef struct server {
    ENetHost*       host;
    player_t*       players;
    protocol_t      protocol;
    physics_t       physics;
    flight_rules    jetpack;
    float           sentry_lifetime;
    mt_rand_t       rand;
    uint16_t        port;
    map_t           s_map;
    global_timers_t global_timers;

    command_t* cmds_map;
    command_t* cmds_list;

    string_node_t* welcome_messages;
    uint8_t        welcome_messages_count;
    string_node_t* periodic_messages;
    uint8_t        periodic_message_count;
    uint8_t*       periodic_delays;

    uint8_t global_ak;
    uint8_t global_ab;
    uint8_t capture_limit;

    const char* manager_passwd;
    const char* admin_passwd;
    const char* mod_passwd;
    const char* guard_passwd;
    const char* trusted_passwd;

    char     map_name[MAP_NAME_MAX + 1];
    char     map_shape[65];
    uint8_t* map_preview;
    size_t   map_preview_len;
    char     server_name[31];
    char     gamemode_name[7];
    char     preset_name[32];
    char     forced_map[MAP_NAME_MAX + 1];
    int      forced_gamemode;
    uint64_t match_started_at;
    uint32_t match_extra_seconds;

    volatile sig_atomic_t running;
    volatile sig_atomic_t console_enabled;

    uint8_t  aim_assist;
    uint16_t fog_distance;
    uint8_t  listen_mode;
    uint8_t  listen_private;
    char     join_code[12];
    uint8_t  features_on;
    uint8_t  first_infected_flag;
    uint8_t  classes_flag;

    /* Host commands queued by other threads, drained inside the tick. */
    struct host_request {
        uint8_t command;
        uint8_t arg1;
        uint8_t arg2;
        uint8_t requester_id; /* 255 = console */
        uint8_t used;
    } host_queue[16];

    event_handlers_t event_handlers;
} server_t;
