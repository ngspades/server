/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#ifndef JSONHELPERS_H
#define JSONHELPERS_H

#include <Util/Log.h>

/* Helpers for reading typed members out of a json-c object into a variable,
 * with a default and a warning when the member is missing. The user of these
 * macros includes json-c. Each expands to a braced block; write `MACRO(...);`.
 *
 *   pj          the json_object* to look in
 *   var         lvalue receiving the value (an indexable int array for arrays)
 *   jsonvar     bare identifier; its spelling is the JSON key
 *   description string literal used in the warning
 *   fallback    default value (an int array of fbsize for arrays)
 *   optional    0 warns when the member is missing, non-zero is silent
 */
#define READ_VAR_FROM_JSON(type, fmt, pj, var, jsonvar, description, fallback, optional)                         \
    {                                                                                                            \
        struct json_object* _##var;                                                                              \
        if (!json_object_object_get_ex(pj, #jsonvar, &_##var)) {                                                 \
            if (!(optional)) {                                                                                   \
                LOG_WARNING("Failed to find " description " in config, falling back to " fmt, fallback);         \
            }                                                                                                    \
            var = fallback;                                                                                      \
        } else {                                                                                                 \
            var = json_object_get_##type(_##var);                                                                \
        }                                                                                                        \
    }

#define READ_INT_FROM_JSON(pj, var, jsonvar, description, fallback, optional) \
    READ_VAR_FROM_JSON(int, "%i", pj, var, jsonvar, description, fallback, optional)
#define READ_DOUBLE_FROM_JSON(pj, var, jsonvar, description, fallback, optional) \
    READ_VAR_FROM_JSON(double, "%lf", pj, var, jsonvar, description, fallback, optional)
#define READ_STR_FROM_JSON(pj, var, jsonvar, description, fallback, optional) \
    READ_VAR_FROM_JSON(string, "\"%s\"", pj, var, jsonvar, description, fallback, optional)

/* A stored array shorter than fbsize is padded from the fallback; extra
 * stored elements are ignored. */
#define READ_INT_ARR_FROM_JSON(pj, var, jsonvar, description, fallback, fbsize, optional)                        \
    {                                                                                                            \
        struct json_object* _##var;                                                                              \
        if (!json_object_object_get_ex(pj, #jsonvar, &_##var)) {                                                 \
            if (!(optional)) {                                                                                   \
                LOG_WARNING("Failed to find " description " in config, falling back to %s", #fallback);          \
            }                                                                                                    \
            for (int i = 0; i < (fbsize); ++i) {                                                                 \
                var[i] = fallback[i];                                                                            \
            }                                                                                                    \
        } else {                                                                                                 \
            size_t _len_##var = json_object_array_length(_##var);                                                \
            for (int i = 0; i < (fbsize); ++i) {                                                                 \
                if ((size_t) i < _len_##var) {                                                                   \
                    var[i] = json_object_get_int(json_object_array_get_idx(_##var, (size_t) i));                 \
                } else {                                                                                         \
                    LOG_WARNING("Config option " #jsonvar "[%i] not found, falling back to %i", i, fallback[i]); \
                    var[i] = fallback[i];                                                                        \
                }                                                                                                \
            }                                                                                                    \
        }                                                                                                        \
    }

#endif
