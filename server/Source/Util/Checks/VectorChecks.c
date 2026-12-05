/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#include <Util/Checks/VectorChecks.h>
#include <math.h>

uint8_t valid_vec3f(vector3f_t vec)
{
    return (uint8_t) (isfinite(vec.x) && isfinite(vec.y) && isfinite(vec.z));
}
