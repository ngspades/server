/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#ifndef TOMLHELPERS_H
#define TOMLHELPERS_H

#include <Server/Structs/MapStruct.h>
#include <Util/Alloc.h>
#include <Util/Log.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <tomlc99/toml.h>
#include <uthash/utlist.h>

/* Helpers for loading the TOML config and map description files with
 * tomlc99. Each macro expands to a braced block; write `MACRO(...);`.
 * A missing or unreadable file, or a missing required table, ends start-up. */

/* `toml` is a toml_table_t* lvalue, `path` a string expression. */
#define TOMLH_READ_FROM_FILE(toml, path)                                 \
    {                                                                    \
        char  toml##_errbuf[200];                                        \
        FILE* toml##_fp = fopen(path, "r");                              \
        if (!toml##_fp) {                                                \
            LOG_ERROR("Cannot find TOML file %s", path);                 \
            exit(EXIT_FAILURE);                                          \
        }                                                                \
        toml = toml_parse_file(toml##_fp, toml##_errbuf, sizeof toml##_errbuf); \
        fclose(toml##_fp);                                               \
        if (!toml) {                                                     \
            LOG_ERROR("Failed to read %s.", path);                       \
            LOG_ERROR("%s", toml##_errbuf);                              \
            exit(EXIT_FAILURE);                                          \
        }                                                                \
    }

#define TOMLH_GET_TABLE(toml, table, table_name)                         \
    {                                                                    \
        table = toml_table_in(toml, table_name);                         \
        if (!table) {                                                    \
            LOG_ERROR("Cannot find table [%s]", table_name);             \
            exit(EXIT_FAILURE);                                          \
        }                                                                \
    }

/* Reads `name` with toml_<type>_in into `<out>_datum`. When absent, warns
 * (unless optional) and assigns the fallback; otherwise assigns `cast`, an
 * expression that may use `<out>_datum`. */
#define TOMLH_GET_VAR(type, table, out, name, cast, fallback, optional)                                         \
    {                                                                                                           \
        toml_datum_t out##_datum = toml_##type##_in(table, name);                                               \
        if (!out##_datum.ok) {                                                                                  \
            if (!(optional)) {                                                                                  \
                LOG_WARNING("Cannot find [%s]%s in config. Falling back to %s", #type, name, #fallback);        \
            }                                                                                                   \
            out = fallback;                                                                                     \
        } else {                                                                                                \
            out = cast;                                                                                         \
        }                                                                                                       \
    }

#define TOMLH_GET_INT(table, out, name, fallback, optional) \
    TOMLH_GET_VAR(int, table, out, name, (int) out##_datum.u.i, fallback, optional)
/* The returned string is malloc'd and owned (leaked) by the caller. */
#define TOMLH_GET_STRING(table, out, name, fallback, optional) \
    TOMLH_GET_VAR(string, table, out, name, out##_datum.u.s, fallback, optional)
#define TOMLH_GET_BOOL(table, out, name, fallback, optional) \
    TOMLH_GET_VAR(bool, table, out, name, (int) out##_datum.u.b, fallback, optional)

/* Fills out[0..size-1]; a cell may be written as a float and is floored. */
#define TOMLH_GET_INT_ARRAY(table, out, name, size, fallback, optional)                                    \
    {                                                                                                      \
        toml_array_t* tomlh_arr = toml_array_in(table, name);                                              \
        int           tomlh_n   = tomlh_arr ? toml_array_nelem(tomlh_arr) : 0;                             \
        for (size_t i = 0; i < (size_t) (size); ++i) {                                                     \
            if ((int) i < tomlh_n) {                                                                       \
                toml_datum_t tomlh_di = toml_int_at(tomlh_arr, (int) i);                                   \
                if (tomlh_di.ok) {                                                                         \
                    out[i] = (int) tomlh_di.u.i;                                                           \
                } else {                                                                                   \
                    toml_datum_t tomlh_dd = toml_double_at(tomlh_arr, (int) i);                            \
                    if (tomlh_dd.ok) {                                                                     \
                        out[i] = (int) floor(tomlh_dd.u.d);                                                \
                    } else {                                                                               \
                        LOG_ERROR("Failed to read %s[%zu] from TOML", name, i);                            \
                        exit(EXIT_FAILURE);                                                                \
                    }                                                                                      \
                }                                                                                          \
            } else {                                                                                       \
                if (!(optional)) {                                                                         \
                    LOG_WARNING("Config option %s[%i] not found, falling back to %i", name, (int) i,       \
                        (int) fallback[i]);                                                                \
                }                                                                                          \
                out[i] = fallback[i];                                                                      \
            }                                                                                              \
        }                                                                                                  \
    }

/* Appends every string of the array to the utlist list `out` (head pointer of
 * string_node_t) and stores the count in `size_out`. */
#define TOMLH_GET_STRING_ARRAY_AS_DL(table, out, size_out, name, optional)                                 \
    {                                                                                                      \
        toml_array_t* tomlh_arr = toml_array_in(table, name);                                              \
        if (!tomlh_arr) {                                                                                  \
            if (optional) {                                                                                \
                size_out = 0;                                                                              \
            } else {                                                                                       \
                LOG_ERROR("Failed to read string array '%s' from TOML", name);                             \
                exit(EXIT_FAILURE);                                                                        \
            }                                                                                              \
        } else {                                                                                           \
            size_out = toml_array_nelem(tomlh_arr);                                                        \
            for (size_t i = 0; i < (size_t) (size_out); ++i) {                                             \
                toml_datum_t tomlh_ds = toml_string_at(tomlh_arr, (int) i);                                \
                if (!tomlh_ds.ok) {                                                                        \
                    LOG_ERROR("Failed to read %s[%zu] from TOML", name, i);                                \
                    exit(EXIT_FAILURE);                                                                    \
                }                                                                                          \
                string_node_t* tomlh_node = ng_malloc(sizeof(string_node_t));                         \
                tomlh_node->string        = (char*) tomlh_ds.u.s;                                          \
                DL_APPEND(out, tomlh_node);                                                                \
            }                                                                                              \
        }                                                                                                  \
    }

/* `out` is a color_t lvalue; the TOML array is [r, g, b]. */
#define TOMLH_GET_RGB_COLOR(table, out, name, fallback, optional)      \
    {                                                                  \
        uint8_t tomlh_rgb[3];                                          \
        TOMLH_GET_INT_ARRAY(table, tomlh_rgb, name, 3, fallback, optional); \
        out.r = tomlh_rgb[0];                                          \
        out.g = tomlh_rgb[1];                                          \
        out.b = tomlh_rgb[2];                                          \
    }

#endif
