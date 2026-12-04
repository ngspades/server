/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#ifndef UTIL_LINE_H
#define UTIL_LINE_H

#include <Util/Types.h>

/* Fills `result` with the block cells on the line from v1 to v2 (both
 * inclusive) and returns how many were written. `result` must have room for
 * 50 entries, which is also the cap on the line length. */
int line_get_blocks(const vector3i_t* v1, const vector3i_t* v2, vector3i_t* result);

#endif
