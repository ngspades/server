/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#ifndef QUEUE_H
#define QUEUE_H

#include <Util/Types.h>
#include <stdint.h>

/* One node of a chunk queue (the compressed map, sent piece by piece). A
 * queue is a doubly linked list used with the utlist DL_* macros: head->prev
 * is the last node and the last node's next is NULL. */
typedef struct queue {
    uint8_t*      block;    /* malloc'd bytes */
    uint32_t      capacity; /* bytes allocated for block */
    uint32_t      length;   /* bytes of block in use */
    struct queue *next, *prev;
} queue_t;

#endif
