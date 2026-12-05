/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#ifndef ALLOC_H
#define ALLOC_H

#include <stddef.h>

/* Allocation helpers that never return NULL: running out of memory is
 * reported on stderr and ends the process. */
void* ng_malloc(size_t size);
void* ng_calloc(size_t num, size_t size);

#endif
