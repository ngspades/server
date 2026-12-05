/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */
#ifndef EVENTS_H
#define EVENTS_H

#include <Server/Structs/PlayerStruct.h>
#include <Util/Alloc.h>
#include <Util/Log.h>
#include <uthash/utlist.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

enum { EVENT_CONTINUE, EVENT_BREAK };
enum { EVENT_FIRST, EVENT_LAST };

/* Declares callback/listener types and subscribe, unsubscribe and run functions
   for one event. Listeners live in server->event_handlers.<event>. */
#define EVENT(event, ...)                                                                \
    typedef int (*event##Callback)(server_t * server, __VA_ARGS__);                      \
    typedef struct event##Listener_t {                                                   \
        event##Callback           callback;                                              \
        struct event##Listener_t* next;                                                  \
    } event##Listener_t;                                                                 \
    void on_##event##_subscribe(server_t* server, event##Callback callback, int position); \
    void on_##event##_unsubscribe(server_t* server, event##Callback callback);           \
    void on_##event##_run(server_t* server, __VA_ARGS__);

/* Defines the functions declared by EVENT. argumentNames is the parenthesised
   list of argument names (e.g. (server, player)). */
#define EVENT_DEFINITION(event, argumentNames, ...)                                      \
    void on_##event##_subscribe(server_t* server, event##Callback callback, int position) \
    {                                                                                    \
        event##Listener_t* node = ng_malloc(sizeof *node);                          \
        node->callback          = callback;                                              \
        if (position == EVENT_LAST) {                                                    \
            LL_APPEND(server->event_handlers.event, node);                               \
        } else {                                                                         \
            LL_PREPEND(server->event_handlers.event, node);                              \
        }                                                                                \
    }                                                                                    \
    void on_##event##_unsubscribe(server_t* server, event##Callback callback)            \
    {                                                                                    \
        event##Listener_t* found = NULL;                                                 \
        LL_SEARCH_SCALAR(server->event_handlers.event, found, callback, callback);       \
        if (found == NULL) {                                                             \
            return;                                                                      \
        }                                                                                \
        LL_DELETE(server->event_handlers.event, found);                                  \
        free(found);                                                                     \
    }                                                                                    \
    void on_##event##_run(server_t* server, __VA_ARGS__)                                 \
    {                                                                                    \
        event##Listener_t* it = server->event_handlers.event;                            \
        while (it != NULL) {                                                             \
            if (it->callback argumentNames == EVENT_BREAK) {                             \
                break;                                                                   \
            }                                                                            \
            it = it->next;                                                               \
        }                                                                                \
    }

/* A player disconnected; the argument is that player. */
EVENT(player_disconnect, player_t* player)

#endif
