/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#include <Server/Server.h>

/* /shutdown: the main loop ends */
void cmd_shutdown(void* p_server, command_args_t arguments)
{
    (void) arguments;
    ((server_t*) p_server)->running = 0;
}
