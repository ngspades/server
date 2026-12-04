/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#ifndef CONSOLE_H
#define CONSOLE_H

/* Thread routine of the operator console; `arg` is the server_t*. */
void* server_console(void* arg);

/* Called from the signal handling when Ctrl-C is seen. */
void handle_sigint(void);

#endif
