/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#include <Util/Alloc.h>
#include <Util/Compress.h>
#include <Util/Log.h>
#include <stdlib.h>
#include <string.h>
#include <uthash/utlist.h>
#include <zlib.h>

#define COMPRESSION_LEVEL 5

static queue_t* new_node(uint32_t chunk_size)
{
    queue_t* node = ng_malloc(sizeof(queue_t));
    node->block    = ng_malloc(chunk_size);
    node->capacity = chunk_size;
    node->length   = 0;
    node->next = node->prev = NULL;
    return node;
}

static void free_node(queue_t* node)
{
    free(node->block);
    free(node);
}

void compress_queue_free(queue_t** queue)
{
    queue_t *node, *tmp;
    DL_FOREACH_SAFE(*queue, node, tmp)
    {
        DL_DELETE(*queue, node);
        free_node(node);
    }
    *queue = NULL;
}

queue_t* compress_queue(server_t* server, uint8_t* data, uint32_t length, uint32_t chunkSize)
{
    (void) server;
    if (chunkSize == 0) {
        return NULL;
    }

    z_stream zs;
    memset(&zs, 0, sizeof zs);
    if (deflateInit(&zs, COMPRESSION_LEVEL) != Z_OK) {
        LOG_ERROR("Failed to initialise the compressor");
        return NULL;
    }
    zs.next_in  = data;
    zs.avail_in = length;

    queue_t* head = NULL;
    int ok        = 1;

    for (;;) {
        queue_t* node = new_node(chunkSize);
        zs.next_out   = node->block;
        zs.avail_out  = chunkSize;

        int rc       = deflate(&zs, Z_FINISH);
        node->length = chunkSize - zs.avail_out;

        if (rc != Z_OK && rc != Z_STREAM_END) {
            ok = 0;
            free_node(node);
            break;
        }
        if (rc == Z_STREAM_END) {
            /* A stream ending on a block boundary leaves an empty node: drop it. */
            if (node->length == 0) {
                free_node(node);
            } else {
                DL_APPEND(head, node);
            }
            break;
        }
        if (zs.avail_out != 0) {
            /* Finishing with room left must have ended the stream. */
            ok = 0;
            free_node(node);
            break;
        }
        DL_APPEND(head, node);
    }

    deflateEnd(&zs);
    if (!ok) {
        LOG_ERROR("Failed to compress data");
        compress_queue_free(&head);
        return NULL;
    }
    return head;
}

queue_t* compress_map(map_store_t* map, uint32_t chunk_size, size_t* vxl_bytes)
{
    if (chunk_size == 0) {
        return NULL;
    }

    z_stream zs;
    memset(&zs, 0, sizeof zs);
    if (deflateInit(&zs, COMPRESSION_LEVEL) != Z_OK) {
        LOG_ERROR("Failed to initialise the compressor");
        return NULL;
    }

    uint8_t* slice = ng_malloc(COMPRESS_MAP_SLICE);
    struct vxlwrite writer;
    if (!vxlwrite_begin(&writer, &map->vxl)) {
        free(slice);
        deflateEnd(&zs);
        return NULL;
    }

    queue_t* head = NULL;
    queue_t* tail = new_node(chunk_size);
    DL_APPEND(head, tail);

    size_t total = 0;
    int ok       = 1;
    const size_t column_max = VXLWRITE_COLUMN_MAX(map->size_z);

    while (ok && !vxlwrite_done(&writer)) {
        size_t used = 0;
        while (!vxlwrite_done(&writer) && COMPRESS_MAP_SLICE - used >= column_max) {
            used += vxlwrite_column(&writer, slice + used);
        }
        total += used;

        int flush   = vxlwrite_done(&writer) ? Z_FINISH : Z_NO_FLUSH;
        zs.next_in  = slice;
        zs.avail_in = (uInt) used;

        for (;;) {
            zs.next_out  = tail->block + tail->length;
            zs.avail_out = tail->capacity - tail->length;
            int rc       = deflate(&zs, flush);
            tail->length = tail->capacity - zs.avail_out;

            if (rc == Z_STREAM_ERROR) {
                ok = 0;
                break;
            }
            if (rc == Z_STREAM_END) {
                break;
            }
            if (zs.avail_out == 0) {
                queue_t* fresh = new_node(chunk_size);
                DL_APPEND(head, fresh);
                tail = fresh;
                continue;
            }
            if (flush == Z_FINISH) {
                ok = 0; /* finishing must end the stream */
            }
            break;
        }
    }

    vxlwrite_end(&writer);
    free(slice);
    deflateEnd(&zs);

    if (!ok) {
        compress_queue_free(&head);
        return NULL;
    }

    /* Never leave an empty trailing node. */
    if (tail->length == 0 && head != tail) {
        DL_DELETE(head, tail);
        free_node(tail);
    }
    if (vxl_bytes != NULL) {
        *vxl_bytes = total;
    }
    return head;
}
