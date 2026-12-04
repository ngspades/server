/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#pragma once

#include <Util/Types.h>
#include <uthash/uthash.h>

/* Forward names used by several headers before the full definitions. */
typedef struct player player_t;
typedef struct server server_t;

/* A login role. access_password points at the server's password pointer. */
typedef struct permissions {
    char          access_level[32];
    const char**  access_password;
    uint8_t       perm_level_offset;
} permissions_t;

/* Arguments handed to a command handler. argv[0] is the command word. */
typedef struct command_args {
    player_t* player;
    server_t* server;
    uint8_t   console;
    uint32_t  permissions;
    uint32_t  argc;
    char*     argv[32];
} command_args_t;

/* A registered command (hash + list node). */
typedef struct command {
    char            id[30];
    uint8_t         parse_args;
    void          (*execute)(void* p_server, command_args_t arguments);
    uint32_t        permissions;
    char            description[1024];
    UT_hash_handle  hh;
    struct command* next;
} command_t;

/* Row of the static table of built-in commands. */
typedef struct command_manager {
    char     id[30];
    uint8_t  parse_args;
    void   (*command)(void* p_server, command_args_t arguments);
    uint32_t permissions;
    char     description[1024];
} command_manager_t;
