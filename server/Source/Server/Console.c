/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#include <Server/Commands/Commands.h>
#include <Server/Console.h>
#include <Server/Server.h>
#include <Server/Structs/ServerStruct.h>
#include <Util/Log.h>
#include <pthread.h>
#include <readline/history.h>
#include <readline/readline.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef __APPLE__
/* macOS ships libedit in place of readline; supply the two missing calls */
static void rl_replace_line(const char* text, int clear_undo)
{
    (void) text;
    (void) clear_undo;
}

static void rl_clear_history(void)
{
}
#endif

#define CONSOLE_PROMPT   "\033[0;34mConsole> \033[0;37m"
#define SHUTDOWN_GRACE_S 5

/* true while the exit confirmation question is unanswered */
static volatile int exit_pending = 0;

static void pause_seconds(long seconds)
{
    struct timespec span;
    span.tv_sec  = seconds;
    span.tv_nsec = 0;
    nanosleep(&span, NULL);
}

void handle_sigint(void)
{
    printf("\n");
    exit_pending = 1;
    LOG_INFO_WITHOUT_TIME("Are you sure you want to exit? (Y/n)\n");
    rl_replace_line("", 0);
    rl_on_new_line();
    rl_redisplay();
}

/* Runs one line typed at the prompt. Returns 1 when the console should end. */
static int dispatch_line(server_t* server, char* line)
{
    if (exit_pending) {
        if (strcmp(line, "n") != 0) {
            return 1;
        }
        exit_pending = 0;
        return 0;
    }
    if (line[0] == '\0') {
        return 0;
    }
    add_history(line);
    pthread_mutex_lock(&server_lock);
    command_handle(server, NULL, line, 1);
    pthread_mutex_unlock(&server_lock);
    return 0;
}

void* server_console(void* arg)
{
    server_t* server = (server_t*) arg;

    if (!server->console_enabled) {
        /* embedded listen server without a terminal: readline would hit end of
           input and stop the server, so idle until it is shut down elsewhere */
        while (server->running) {
            pause_seconds(1);
        }
        return 0;
    }

    for (;;) {
        char* typed = readline(CONSOLE_PROMPT);
        if (typed == NULL) {
            break;
        }
        int finished = dispatch_line(server, typed);
        free(typed);
        if (finished) {
            break;
        }
    }

    rl_clear_history();
    stop_server();
    /* give the server a few seconds to wind down on its own */
    pause_seconds(SHUTDOWN_GRACE_S);
    LOG_ERROR("Server did not respond for 5 seconds. Killing it with fire...");
    exit(-1);
    return 0;
}
