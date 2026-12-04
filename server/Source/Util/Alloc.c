/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#include <Util/Alloc.h>
#include <Util/Log.h>
#include <stdlib.h>

void* ng_malloc(size_t size)
{
    void* mem = malloc(size);
    if (mem == NULL) {
        LOG_ERROR("malloc() failed to allocate %zu bytes of memory", size);
        abort();
    }
    return mem;
}

void* ng_calloc(size_t num, size_t size)
{
    void* mem = calloc(num, size);
    if (mem == NULL) {
        LOG_ERROR("calloc() failed to allocate %zu bytes of memory", num * size);
        abort();
    }
    return mem;
}
