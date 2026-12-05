/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#ifndef COMMANDS_H
#define COMMANDS_H

#include <Server/MapStore.h>
#include <Server/Structs/ServerStruct.h>

/* Command registry and dispatcher (CommandManager.c). */

/* Whether `player` may use something that needs `permission` (a bit mask).
   The console holds every permission. */
uint8_t player_has_permission(server_t* server, player_t* player, uint8_t console, uint32_t permission);

/* Runs one input line that starts with '/'. `player` is NULL for the
   console, remote console and plugin lines. */
void command_handle(server_t* server, player_t* player, char* message, uint8_t console);

/* Fills the registry with every built-in command. */
void command_populate_all(server_t* server);

/* Drops every registered command. */
void free_all_commands(server_t* server);

void command_create(server_t* server,
                    uint8_t   parse_args,
                    void (*command)(void* server, command_args_t arguments),
                    char     id[30],
                    char     description[1024],
                    uint32_t permissions);

void command_free(server_t* server, command_t* command);

#endif
