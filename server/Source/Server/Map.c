/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

/* Map loading and the lookup of a map's files on disk. */

#include <Server/Map.h>

#include <Server/BlockHealth.h>
#include <Server/BotPlanner.h>
#include <Server/EventLog.h>
#include <Server/MapPreview.h>
#include <Server/MapStore.h>
#include <Server/Profile.h>
#include <Server/Proto10/Session.h>
#include <Server/Structs/ServerStruct.h>
#include <Util/DataDir.h>
#include <Util/Log.h>
#include <Util/Nanos.h>
#include <errno.h>
#include <ngmap/ngmap.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <zlib.h>
#ifdef _WIN32
    #include <direct.h>
#endif

#define BUNDLED_MAPS "Resources/maps"

static char user_maps[512];

void map_set_user_dir(const char* dir)
{
    snprintf(user_maps, sizeof user_maps, "%s", dir != NULL ? dir : "");
}

const char* map_user_dir_get(void)
{
    return user_maps;
}

static int can_open(const char* path)
{
    FILE* f = fopen(path, "rb");
    if (f == NULL) {
        return 0;
    }
    fclose(f);
    return 1;
}

/* Fills bases[] with the folders to search, in order; returns how many. */
static int search_bases(char bases[3][512])
{
    int n = 0;
    if (user_maps[0] != '\0') {
        snprintf(bases[n++], 512, "%s", user_maps);
    }
    snprintf(bases[n++], 512, "%s", BUNDLED_MAPS);
    char data_maps[512];
    data_path(data_maps, sizeof data_maps, "maps");
    if (strcmp(data_maps, BUNDLED_MAPS) != 0) {
        snprintf(bases[n++], 512, "%s", data_maps);
    }
    return n;
}

void map_file_path(char* out, size_t size, const char* name, const char* ext)
{
    char bases[3][512];
    int  n = search_bases(bases);
    for (int i = 0; i < n; i++) {
        char probe[1100];
        snprintf(probe, sizeof probe, "%s/%s/%s.vxl", bases[i], name, name);
        if (can_open(probe)) {
            snprintf(out, size, "%s/%s/%s.%s", bases[i], name, name, ext);
            return;
        }
    }
    snprintf(out, size, "%s/%s/%s.%s", BUNDLED_MAPS, name, name, ext);
}

int map_ngmap_folder(char* out, size_t size, const char* name)
{
    char bases[3][512];
    int  n = search_bases(bases);
    for (int i = 0; i < n; i++) {
        char a[1100], b[1100];
        snprintf(a, sizeof a, "%s/%s/%s.ngmap", bases[i], name, name);
        snprintf(b, sizeof b, "%s/%s/%s.toml", bases[i], name, name);
        if (can_open(a) && can_open(b)) {
            snprintf(out, size, "%s/%s", bases[i], name);
            return 1;
        }
    }
    return 0;
}

/* Reads a whole file into a fresh buffer; NULL when it cannot be read. */
static uint8_t* slurp(const char* path, size_t* len)
{
    FILE* f = fopen(path, "rb");
    if (f == NULL) {
        return NULL;
    }
    uint8_t* buf = NULL;
    size_t   cap = 0, used = 0;
    for (;;) {
        if (used == cap) {
            size_t   bigger = cap ? cap * 2 : 1 << 20;
            uint8_t* grown  = realloc(buf, bigger);
            if (grown == NULL) {
                free(buf);
                fclose(f);
                return NULL;
            }
            buf = grown;
            cap = bigger;
        }
        size_t got = fread(buf + used, 1, cap - used, f);
        if (got == 0) {
            break;
        }
        used += got;
    }
    fclose(f);
    if (used == 0) {
        free(buf);
        buf = malloc(1);
    }
    *len = used;
    return buf;
}

/* Tries "<path minus .vxl>.ngmap". On success the map is filled and the encoded
   bytes are returned. */
static uint8_t* load_ngmap_sibling(server_t* server, const char* path, size_t* len)
{
    size_t plen = strlen(path);
    if (plen < 4 || strcmp(path + plen - 4, ".vxl") != 0) {
        return NULL;
    }
    char sibling[1100];
    snprintf(sibling, sizeof sibling, "%.*s.ngmap", (int) (plen - 4), path);
    uint8_t* bytes = slurp(sibling, len);
    if (bytes == NULL) {
        return NULL;
    }
    int err = map_store_read_ngmap(&server->s_map.map, bytes, *len);
    if (err == NGMAP_OK) {
        return bytes;
    }
    if (err == NGMAP_ERR_ARGS) {
        LOG_WARNING("Map %s: its ngmap is not the size its toml names; using the VXL", server->map_name);
    } else {
        LOG_WARNING("Map %s: its ngmap is unusable (%s); using the VXL", server->map_name, ngmap_strerror(err));
    }
    free(bytes);
    return NULL;
}

static void ensure_dir(const char* dir)
{
#ifdef _WIN32
    _mkdir(dir);
#else
    mkdir(dir, 0755);
#endif
}

uint8_t map_load(server_t* server, const char* path, int map_size[3])
{
    LOG_STATUS("Loading map");
    proto10_session_map_loaded();

    map_store_t* map = &server->s_map.map;
    if (map_store_live(map)) {
        map_store_free(map);
    }
    server->map_shape[0] = '\0';
    map_preview_free(server);
    map_store_create(map, map_size[0], map_size[1], map_size[2]);
    server->s_map.map_size = 0;

    uint8_t* stream      = NULL;
    size_t   stream_size = 0;
    char     save[1200]  = "";
    int      readable    = 1;

    if (!profile_is_075()) {
        stream = load_ngmap_sibling(server, path, &stream_size);
    }

    if (stream == NULL) {
        size_t   vxl_size = 0;
        uint8_t* vxl      = slurp(path, &vxl_size);
        if (vxl == NULL) {
            LOG_ERROR("Cannot read map file %s: %s", path, strerror(errno));
            exit(EXIT_FAILURE);
        }
        server->s_map.map_size = (uint32_t) vxl_size;
        if (vxl_size > map_store_write_bound(map)) {
            LOG_ERROR("Map file %s is too big for its size: set the right map size in its toml", path);
            map_store_free(map);
            free(vxl);
            server->running = 0;
            return 0;
        }
        LOG_STATUS("Transforming map from VXL");
        readable = map_store_read(map, vxl, vxl_size) ? 1 : 0;
        if (!readable) {
            LOG_ERROR("Map file %s is not a %dx%dx%d map", path, map_size[0], map_size[1], map_size[2]);
            evt_log(NULL, "map", "action=refused why=vxl name=%s", server->map_name);
        }
        if (!profile_is_075()) {
            char dir[512];
            data_path(dir, sizeof dir, "ngmap");
            ensure_dir(dir);
            uLong crc = crc32(0L, Z_NULL, 0);
            crc       = crc32(crc, vxl, (uInt) vxl_size);
            snprintf(save, sizeof save, "%s/%08lx-%zu.ngmap", dir, (unsigned long) crc, vxl_size);
            stream = slurp(save, &stream_size);
        }
        free(vxl);
    }
    LOG_STATUS("Finished loading map");

    if (readable) {
        uint64_t t0 = get_real_nanos();
        map_store_shape(map, server->map_shape);
        LOG_INFO("Map shape %s", server->map_shape);
        evt_log(NULL,
                "map",
                "action=shape hash=%s ms=%llu",
                server->map_shape,
                (unsigned long long) ((get_real_nanos() - t0) / 1000000ULL));
        map_preview_make(server, map);
    } else {
        evt_log(NULL, "map", "action=shape_refused why=vxl");
    }

    if (stream != NULL) {
        proto10_session_map_stored(server, stream, stream_size, save[0] != '\0' ? "kept" : "map");
        free(stream);
    }

    planner_map_loaded(server);
    block_health_reset();
    proto10_session_map_ready(server, save[0] != '\0' ? save : NULL);
    return 1;
}
