/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#include <Util/Log.h>
#include <stdarg.h>
#include <stdio.h>
#include <time.h>

void log_print_with_time(const char* format, ...)
{
    char stamp[64];
    char text[1024];
    time_t now = time(NULL);
    struct tm local;

#ifdef _WIN32
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif

    if (strftime(stamp, sizeof stamp, "%d/%m %H:%M:%S", &local) == 0) {
        return;
    }

    va_list args;
    va_start(args, format);
    vsnprintf(text, sizeof text, format, args);
    va_end(args);

    printf("\x1B[38;2;210;10;200m%s\x1B[0;37m %s", stamp, text);
    /* Output may be redirected to a file when running in the background. */
    fflush(stdout);
}
