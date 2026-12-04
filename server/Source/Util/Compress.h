/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#ifndef COMPRESS_H
#define COMPRESS_H

#include <Server/MapStore.h>
#include <Server/Structs/ServerStruct.h>
#include <Util/Queue.h>
#include <Util/Types.h>

#ifndef DEFAULT_COMPRESS_CHUNK_SIZE
    #define DEFAULT_COMPRESS_CHUNK_SIZE 8192
#endif

/* Compresses `data` into a queue of zlib chunks of at most chunkSize bytes.
 * Returns NULL on failure. */
queue_t* compress_queue(server_t* server, uint8_t* data, uint32_t length, uint32_t chunkSize);

/* How many bytes of VXL are generated and handed to the compressor at once. */
#define COMPRESS_MAP_SLICE (64 * 1024)

/* Produces the map as a zlib-compressed VXL in chunk_size blocks. The VXL is
 * fed to the compressor a slice of columns at a time, so it never exists
 * whole in memory. Returns NULL when out of memory; *vxl_bytes (if not NULL)
 * receives the size of the uncompressed VXL. */
queue_t* compress_map(map_store_t* map, uint32_t chunk_size, size_t* vxl_bytes);

/* Frees every node and its block; *queue becomes NULL. */
void compress_queue_free(queue_t** queue);

#endif
