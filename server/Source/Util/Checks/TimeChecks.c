/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#include <Util/Checks/TimeChecks.h>

uint8_t diff_is_older_then(uint64_t timeNow, uint64_t* timeBefore, uint64_t timeDiff)
{
    uint64_t elapsed = timeNow - *timeBefore; /* wraps on purpose */
    if (elapsed < timeDiff) {
        return 0;
    }
    *timeBefore = timeNow;
    return 1;
}

uint8_t diff_is_older_then_dont_update(uint64_t timeNow, uint64_t timeBefore, uint64_t timeDiff)
{
    return (uint8_t) ((timeNow - timeBefore) >= timeDiff);
}
