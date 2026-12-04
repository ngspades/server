/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#pragma once

typedef struct physics {
    float ftotclk;   /* seconds since server start */
    float fsynctics; /* seconds covered by the last tick */
} physics_t;
