// Copyright (c) 2026 ngspades contributors
// SPDX-License-Identifier: MIT
#ifndef MAPSTORE_H
#define MAPSTORE_H

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <maphash/maphash.h>
#include <ngmap/ngmap_libvxl.h>
#include <vxl/libvxl.h>
#include <vxlwrite/vxlwrite.h>

/* Every access the server makes to the map goes through here, on
   libvxl, the client's map library (common/vxl): the solid cells as a
   bitset, a colour only for the cells that touch the air, the only ones a
   VXL file has one for. 6.5 to 9 MiB at 512 and about 32 MiB at 1024,
   where the earlier dense map library, 4 bytes a cell, held 64 and 256 MiB
   (docs/map-memory.md); is_solid three times faster at 1024. The bitset is
   width * height * depth bits whatever the size (4 MiB at 512 x 512 x 128,
   32 MiB at 2048 x 2048 x 64, 64 MiB at 2048 x 2048 x 128, 128 MiB at the
   codec's 2048 x 2048 x 256): the dense array of 4 bytes a cell would have
   been 2 and 4 GiB there. Any width and height up to 2048 and any depth up
   to 256 (NGMAP_MAX_*) is held; a column is ceil(depth / 64) words
   (map_column_words).

   The answers are the ones libmapvxl gave, so a match plays event for
   event the same (tools/bench.py check): a colour is 0xFFRRGGBB, an empty
   cell's the default dirt colour, a column with no solid cell has its top
   at 0. One difference is libvxl's own: a cell buried by a block built
   against it loses its colour, and the default dirt shows if it is dug out
   again, as on every client (they run libvxl too and are told only of the
   cell that changed), so a late joiner now sees what the others see.

   Every call takes any coordinates. The bots and the CTF goals look round
   points that may be off a small map; such a read crashed the server on 14
   maps of the maps repository. A coordinate cast to uint16_t from a
   negative number arrives as 65535 and is off the map too. Off the map is
   air (colour 0), a column off it has its top at 0, z = size_z is air, a
   write off it does nothing. The sizes are size_x, size_y and size_z. */
typedef struct map_store {
    uint16_t          size_x;
    uint16_t          size_y;
    uint16_t          size_z;
    uint8_t           live; /* created and not freed */
    /* a map loaded (the high 32 bits) and every change to it (the low ones)
       has a version of its own: what is made from the map (the 0.75
       profile's compressed VXL) is good while the version is the same */
    uint64_t          version;
    struct libvxl_map vxl;
} map_store_t;

static inline void map_store_new_version(map_store_t* map)
{
    map->version = ((map->version >> 32) + 1) << 32;
}

#define MAP_STORE_DEFAULT_COLOR 0xFF674028u

/* The bottom two layers are water and bedrock whatever the map's depth: a
   cell at or below map_water_z is never dug, blown up or built on, and
   anything that reaches size_z - 1 is in the water. Maps are 1 to 256
   cells deep (NGMAP_MAX_DEPTH), so nothing may assume the classic 64. */
static inline int map_water_z(const map_store_t* map)
{
    return (int) map->size_z - 2;
}

static inline int map_inside(const map_store_t* map, int x, int y, int z)
{
    return x >= 0 && y >= 0 && z >= 0 && x < map->size_x && y < map->size_y && z < map->size_z;
}

static inline int map_store_live(const map_store_t* map)
{
    return map->live;
}

/* an empty map of that size (its bottom layer solid, as libvxl makes one);
   1 on success */
static inline int map_store_create(map_store_t* map, int size_x, int size_y, int size_z)
{
    uint64_t version = map->version;
    memset(map, 0, sizeof *map);
    map->version = version;
    map_store_new_version(map);
    if (!libvxl_create(&map->vxl, (size_t) size_x, (size_t) size_y, (size_t) size_z, NULL, 0)) {
        return 0;
    }
    map->size_x = (uint16_t) size_x;
    map->size_y = (uint16_t) size_y;
    map->size_z = (uint16_t) size_z;
    map->live   = 1;
    return 1;
}

static inline void map_store_free(map_store_t* map)
{
    if (map->live) {
        libvxl_free(&map->vxl);
    }
    map->live = 0;
}

/* the map from VXL bytes, at the size it was created with; 0 when the bytes
   are not a map of that size */
static inline int map_store_read(map_store_t* map, const uint8_t* vxl, size_t len)
{
    int size_x = map->size_x, size_y = map->size_y, size_z = map->size_z;
    map_store_free(map);
    map_store_new_version(map);
    int ok = libvxl_create(&map->vxl, (size_t) size_x, (size_t) size_y, (size_t) size_z, vxl, len);
    if (!ok) {
        /* a half read map is no map: an empty one of that size instead */
        libvxl_free(&map->vxl);
        libvxl_create(&map->vxl, (size_t) size_x, (size_t) size_y, (size_t) size_z, NULL, 0);
    }
    map->size_x = (uint16_t) size_x;
    map->size_y = (uint16_t) size_y;
    map->size_z = (uint16_t) size_z;
    map->live   = 1;
    return ok;
}

/* the map from an ngmap stream, decoded straight into it (no VXL bytes in
   between: common/ngmap/ngmap_libvxl.h), at the size it was created with;
   NGMAP_OK, else the error and the map is left as it was */
static inline int map_store_read_ngmap(map_store_t* map, const uint8_t* data, size_t len)
{
    struct libvxl_map built;
    int err = ngmap_decode_libvxl(data, len, &built, map->size_x, map->size_y, map->size_z);
    if (err == NGMAP_OK) {
        libvxl_free(&map->vxl);
        map->vxl = built;
        map_store_new_version(map);
    }
    return err;
}

/* the most map_store_write may write (common/vxlwrite: a column holds up to
   size_z spans) */
static inline size_t map_store_write_bound(const map_store_t* map)
{
    return vxlwrite_bound(&map->vxl);
}

/* the map as VXL bytes into out (map_store_write_bound bytes); the size.
   Not libvxl_write: it never ends an all-air column (Empty_ocean's) and
   writes past any buffer */
static inline size_t map_store_write(map_store_t* map, uint8_t* out)
{
    return vxlwrite_map(&map->vxl, out);
}

/* dst becomes a copy of src (dst created at the same size) */
static inline void map_store_copy(map_store_t* dst, const map_store_t* src)
{
    const struct libvxl_map* s = &src->vxl;
    struct libvxl_map*       d = &dst->vxl;
    size_t bits = (s->width * s->height * s->depth + (sizeof(size_t) * 8 - 1)) / (sizeof(size_t) * 8);
    memcpy(d->geometry, s->geometry, bits * sizeof(size_t));
    size_t chunks = ((s->width + LIBVXL_CHUNK_SIZE - 1) / LIBVXL_CHUNK_SIZE) *
                    ((s->height + LIBVXL_CHUNK_SIZE - 1) / LIBVXL_CHUNK_SIZE);
    for (size_t i = 0; i < chunks; i++) {
        if (d->chunks[i].length < s->chunks[i].index) {
            d->chunks[i].blocks = (struct libvxl_block*) realloc(d->chunks[i].blocks,
                                                                 s->chunks[i].length * sizeof(struct libvxl_block));
            d->chunks[i].length = s->chunks[i].length;
        }
        memcpy(d->chunks[i].blocks, s->chunks[i].blocks, s->chunks[i].index * sizeof(struct libvxl_block));
        d->chunks[i].index = s->chunks[i].index;
    }
}

/* A column's solid cells are a run of size_z bits of libvxl's bitset, from
   bit (x + y * size_x) * size_z on, so a column is ceil(size_z / 64) words
   of 64 bits (bit z of word z / 64 for cell z; the bits past size_z are 0).
   The classic map, 64 deep, is exactly one word a column; a 256 deep one
   (NGMAP_MAX_DEPTH) is four. */
#define MAP_COLUMN_WORDS_MAX 4

static inline int map_column_words_count(const map_store_t* map)
{
    return (map->size_z + 63) / 64;
}

/* up to 64 bits of the bitset from bit `bit` on, the first in bit 0 */
static inline uint64_t _map_geometry_bits(const struct libvxl_map* v, size_t bit, int n)
{
    uint64_t w;
    if (sizeof(size_t) == 8) {
        size_t   at = bit >> 6;
        unsigned sh = (unsigned) (bit & 63);
        w           = (uint64_t) v->geometry[at] >> sh;
        if (sh != 0 && (int) sh + n > 64) {
            w |= (uint64_t) v->geometry[at + 1] << (64 - sh);
        }
    } else {
        w = 0;
        for (int i = 0; i < n; i++) {
            size_t b = bit + (size_t) i;
            w |= (uint64_t) ((v->geometry[b / (sizeof(size_t) * 8)] >> (b % (sizeof(size_t) * 8))) & 1) << i;
        }
    }
    return n >= 64 ? w : (w & (((uint64_t) 1 << n) - 1));
}

/* the column's solid cells into out (map_column_words_count words); all 0
   off the map */
static inline void map_column_words(map_store_t* map, int x, int y, uint64_t* out)
{
    int words = map_column_words_count(map);
    if (x < 0 || y < 0 || x >= map->size_x || y >= map->size_y) {
        for (int k = 0; k < words; k++) {
            out[k] = 0;
        }
        return;
    }
    size_t first = ((size_t) x + (size_t) y * map->size_x) * map->size_z;
    for (int k = 0; k < words; k++) {
        int n  = map->size_z - 64 * k;
        out[k] = _map_geometry_bits(&map->vxl, first + (size_t) k * 64, n > 64 ? 64 : n);
    }
}

/* the column's solid cells below z 64 (bit z for cell z): all of them on
   the classic map; a deeper map's other words are map_column_words's. 0 off
   the map. */
static inline uint64_t map_column(map_store_t* map, int x, int y)
{
    if (x < 0 || y < 0 || x >= map->size_x || y >= map->size_y) {
        return 0;
    }
    int n = map->size_z > 64 ? 64 : map->size_z;
    return _map_geometry_bits(&map->vxl, ((size_t) x + (size_t) y * map->size_x) * map->size_z, n);
}

static inline int map_solid(map_store_t* map, int x, int y, int z)
{
    if (!map_inside(map, x, y, z)) {
        return 0;
    }
    return libvxl_map_issolid(&map->vxl, x, y, z);
}

/* the column's smallest solid z (its top surface), 0 when it has none */
static inline int map_top(map_store_t* map, int x, int y)
{
    if (x < 0 || y < 0 || x >= map->size_x || y >= map->size_y) {
        return 0;
    }
    size_t first = ((size_t) x + (size_t) y * map->size_x) * map->size_z;
    for (int z0 = 0; z0 < map->size_z; z0 += 64) {
        int      n = map->size_z - z0;
        uint64_t w = _map_geometry_bits(&map->vxl, first + (size_t) z0, n > 64 ? 64 : n);
        if (w) {
            return z0 + __builtin_ctzll(w);
        }
    }
    return 0;
}

static inline uint32_t map_color(map_store_t* map, int x, int y, int z)
{
    if (!map_inside(map, x, y, z)) {
        return 0;
    }
    if (!libvxl_map_issolid(&map->vxl, x, y, z)) {
        return MAP_STORE_DEFAULT_COLOR;
    }
    return (libvxl_map_get(&map->vxl, x, y, z) & 0x00FFFFFFu) | 0xFF000000u;
}

/* the cell solid, in that colour */
static inline void map_set_color(map_store_t* map, int x, int y, int z, uint32_t color)
{
    if (map_inside(map, x, y, z)) {
        libvxl_map_set(&map->vxl, x, y, z, color & 0x00FFFFFFu);
        map->version++;
    }
}

static inline void map_set_air(map_store_t* map, int x, int y, int z)
{
    if (map_inside(map, x, y, z)) {
        libvxl_map_setair(&map->vxl, x, y, z);
        map->version++;
    }
}

/* the map's shape hash (common/maphash: every column's solid cells) into
   hex_out, 65 bytes; the server list finds a map by it */
static inline void map_store_shape(map_store_t* map, char hex_out[65])
{
    maphash_sha256_t ctx;
    maphash_sha256_init(&ctx);
    for (int y = 0; y < map->size_y; y++) {
        for (int x = 0; x < map->size_x; x++) {
            uint64_t words[MAP_COLUMN_WORDS_MAX];
            map_column_words(map, x, y, words);
            maphash_column_words(&ctx, words, map_column_words_count(map));
        }
    }
    maphash_hex(&ctx, hex_out);
}

#endif
