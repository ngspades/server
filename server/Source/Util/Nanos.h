/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#ifndef NANOS_H
#define NANOS_H

#include <Util/Types.h>

/* Game clock in nanoseconds: drives every game timer. Runs SP_TIME_SCALE
 * times faster than real time in tests. */
uint64_t get_nanos(void);
/* The same clock in whole seconds. */
uint64_t get_game_seconds(void);
/* Real wall clock in nanoseconds: network deadlines, measurements. */
uint64_t get_real_nanos(void);
/* Value of the SP_TIME_SCALE environment variable; 1 when unset or invalid. */
double get_time_scale(void);
/* SP_FAST: the game clock counts ticks and the loop never sleeps. */
int get_fast_mode(void);
/* Advances game time by one tick in SP_FAST mode. */
void fast_tick(void);

#endif
