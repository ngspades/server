/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#include <Util/Alloc.h>
#include <Util/DataStream.h>
#include <stdlib.h>
#include <string.h>

/* Reserve the next `count` bytes: returns where they start and moves the
   cursor past them, or NULL (cursor untouched) when they do not fit. */
static uint8_t* claim(stream_t* s, uint32_t count)
{
    if (s->pos > s->length || count > s->length - s->pos) {
        return NULL;
    }
    uint8_t* where = s->data + s->pos;
    s->pos += count;
    return where;
}

/* integers travel least significant byte first */
static uint32_t load_uint(stream_t* s, uint32_t width)
{
    const uint8_t* src = claim(s, width);
    uint32_t       acc = 0;
    if (src == NULL) {
        return 0;
    }
    while (width-- > 0) {
        acc = (acc << 8) | src[width];
    }
    return acc;
}

static void store_uint(stream_t* s, uint32_t value, uint32_t width)
{
    uint8_t* dst = claim(s, width);
    if (dst == NULL) {
        return;
    }
    for (uint32_t k = 0; k < width; ++k, value >>= 8) {
        dst[k] = (uint8_t) (value & 0xFFu);
    }
}

void stream_create(stream_t* stream, uint32_t length)
{
    stream->pos    = 0;
    stream->length = length;
    stream->data   = ng_malloc(length);
}

void stream_free(stream_t* stream)
{
    free(stream->data);
}

uint32_t stream_left(stream_t* stream)
{
    if (stream->pos >= stream->length) {
        return 0;
    }
    return stream->length - stream->pos;
}

void stream_skip(stream_t* stream, uint32_t skip)
{
    uint32_t avail = stream_left(stream);
    stream->pos += (skip > avail) ? avail : skip;
}

/* ---- reading ---- */

uint8_t stream_read_u8(stream_t* stream)
{
    return (uint8_t) load_uint(stream, 1);
}

uint16_t stream_read_u16(stream_t* stream)
{
    return (uint16_t) load_uint(stream, 2);
}

uint32_t stream_read_u32(stream_t* stream)
{
    return load_uint(stream, 4);
}

float stream_read_f(stream_t* stream)
{
    const uint32_t raw = load_uint(stream, 4);
    float          out;
    memcpy(&out, &raw, sizeof out);
    return out;
}

/* colours are stored blue, green, red[, alpha] */
color_t stream_read_color_rgb(stream_t* stream)
{
    color_t        col;
    const uint8_t* src = claim(stream, 3);
    col.raw            = 0;
    if (src != NULL) {
        col.b = src[0];
        col.g = src[1];
        col.r = src[2];
    }
    return col;
}

color_t stream_read_color_argb(stream_t* stream)
{
    color_t        col;
    const uint8_t* src = claim(stream, 4);
    col.raw            = 0;
    if (src != NULL) {
        col.b = src[0];
        col.g = src[1];
        col.r = src[2];
        col.a = src[3];
    }
    return col;
}

void stream_read_array(stream_t* stream, void* output, uint32_t length)
{
    const uint8_t* src = claim(stream, length);
    if (src != NULL) {
        memcpy(output, src, length);
    }
}

/* ---- writing ---- */

void stream_write_u8(stream_t* stream, uint8_t value)
{
    store_uint(stream, value, 1);
}

void stream_write_u16(stream_t* stream, uint16_t value)
{
    store_uint(stream, value, 2);
}

void stream_write_u32(stream_t* stream, uint32_t value)
{
    store_uint(stream, value, 4);
}

void stream_write_f(stream_t* stream, float value)
{
    uint32_t raw;
    memcpy(&raw, &value, sizeof raw);
    store_uint(stream, raw, 4);
}

void stream_write_vector3f(stream_t* stream, vector3f_t vector)
{
    const float parts[3] = {vector.x, vector.y, vector.z};
    for (int k = 0; k < 3; ++k) {
        stream_write_f(stream, parts[k]);
    }
}

void stream_write_color_3u8(stream_t* stream, uint8_t r, uint8_t g, uint8_t b)
{
    uint8_t* dst = claim(stream, 3);
    if (dst != NULL) {
        dst[0] = b;
        dst[1] = g;
        dst[2] = r;
    }
}

void stream_write_color_4u8(stream_t* stream, uint8_t a, uint8_t r, uint8_t g, uint8_t b)
{
    uint8_t* dst = claim(stream, 4);
    if (dst != NULL) {
        dst[0] = b;
        dst[1] = g;
        dst[2] = r;
        dst[3] = a;
    }
}

void stream_write_color_rgb(stream_t* stream, color_t color)
{
    stream_write_color_3u8(stream, color.r, color.g, color.b);
}

void stream_write_color_argb(stream_t* stream, color_t color)
{
    stream_write_color_4u8(stream, color.a, color.r, color.g, color.b);
}

void stream_write_array(stream_t* stream, const void* array, uint32_t length)
{
    uint8_t* dst = claim(stream, length);
    if (dst != NULL) {
        memcpy(dst, array, length);
    }
}
