/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#ifndef VECTOR_CHECKS_H
#define VECTOR_CHECKS_H

#include <Util/Types.h>
#include <stdint.h>

/* 1 when every component is a finite number (no NaN, no infinity). */
uint8_t valid_vec3f(vector3f_t vec);

#endif
