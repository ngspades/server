/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#pragma once

#include <Util/Types.h>

typedef struct {
    union {
        uint8_t  ip[4];
        uint32_t ip32;
    };
    uint8_t cidr;
} ip_t;
