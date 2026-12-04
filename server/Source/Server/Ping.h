/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */
#ifndef PING_H
#define PING_H

#include <enet/enet.h>

/* ENet intercept hook: answers server-list pings / HELLO before ENet sees them. */
int raw_udp_intercept_callback(ENetHost* host, ENetEvent* event);

struct server;
struct json_object;
/* Builds the server-list details answer (also sent as the master announce info).
   The caller frees it with json_object_put. */
struct json_object* ping_info(struct server* server);

#endif
