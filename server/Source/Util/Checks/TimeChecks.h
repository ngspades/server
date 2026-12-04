/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#ifndef TIMECHECKS_H
#define TIMECHECKS_H

#include <Server/Structs/ServerStruct.h>

/* Rate limit helpers. Both return 1 when at least timeDiff nanoseconds have
 * passed since the stored timestamp. The first one also records timeNow when
 * it succeeds; the second never writes. */
uint8_t diff_is_older_then(uint64_t timeNow, uint64_t* timeBefore, uint64_t timeDiff);
uint8_t diff_is_older_then_dont_update(uint64_t timeNow, uint64_t timeBefore, uint64_t timeDiff);

#endif
