/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

/*
 * The server core: the one server_t, the map lifecycle, the glue between
 * the transports and the protocol code, the 60 Hz tick and the shutdown.
 */

#include <Server/Server.h>

#include <Server/Anticheat.h>
#include <Server/Audit.h>
#include <Server/Bots.h>
#include <Server/Commands/Commands.h>
#include <Server/Conduct.h>
#include <Server/Console.h>
#include <Server/EscapeWatch.h>
#include <Server/EventLog.h>
#include <Server/Flood.h>
#include <Server/GameplayPhysics.h>
#include <Server/Gamemodes/Gamemode.h>
#include <Server/HostPackets.h>
#include <Server/LagComp.h>
#include <Server/Legacy/Ext075.h>
#include <Server/Legacy/Master075.h>
#include <Server/Legacy/Wire075.h>
#include <Server/Map.h>
#include <Server/MapMeta/MapMeta.h>
#include <Server/MapStore.h>
#include <Server/Net/Conn.h>
#include <Server/Net/EnetConn.h>
#include <Server/Net/Online.h>
#include <Server/Net/Worker.h>
#include <Server/NetGuard.h>
#include <Server/Outfit.h>
#include <Server/Packets/Packets.h>
#include <Server/Player.h>
#include <Server/Plugins.h>
#include <Server/Profile.h>
#include <Server/Proto10/Bridge.h>
#include <Server/Proto10/Helicopter.h>
#include <Server/Proto10/Jetpack.h>
#include <Server/Proto10/Mount.h>
#include <Server/Proto10/NetStats.h>
#include <Server/Proto10/Objects.h>
#include <Server/Proto10/Sentry.h>
#include <Server/Proto10/Session.h>
#include <Server/Proto10/World.h>
#include <Server/Rcon.h>
#include <Server/Sky.h>
#include <Server/SpawnProtect.h>
#include <Util/Checks/PlayerChecks.h>
#include <Util/Checks/PositionChecks.h>
#include <Util/Enums.h>
#include <Util/Log.h>
#include <Util/Nanos.h>
#include <Util/TOMLHelpers.h>
#include <mersenne-twister/MT.h>
#include <uthash/utlist.h>

#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
    #include <io.h>
    #include <windows.h>
#else
    #include <unistd.h>
#endif

#ifdef SP_WEB_HOST
    #if !defined(SP_SWITCH_HOST) && defined(__EMSCRIPTEN__)
        #define SP_WEB_LOOP 1
        #include <emscripten.h>
    #endif
#else
    #ifdef __APPLE__
/* libedit has no such switch; the console only needs the name to exist */
int rl_catch_signals = 0;
    #else
        #include <readline/readline.h>
    #endif
#endif

server_t        server;
pthread_mutex_t server_lock;

#ifdef SP_SWITCH_HOST
extern void sd_host_server_started(void);
void        sd_server_request_stop(void)
{
    server.running = 0;
}
#endif

server_t* get_server(void)
{
    return &server;
}

void stop_server(void)
{
    server.running = 0;
}

/* ------------------------------------------------------------------ */
/* Starting a map                                                      */
/* ------------------------------------------------------------------ */

/* Picks the map to play next and leaves server->s_map.current_map on it. */
static const char* pick_map(server_t* srv, int reset)
{
    map_t* m = &srv->s_map;

    if (m->rotation_mode == MAP_ROTATION_RANDOM) {
        uint8_t skip = (uint8_t) (gen_rand_long(&srv->rand) % m->map_count);
        m->current_map = m->map_list;
        while (skip-- > 0 && m->current_map->next != NULL)
            m->current_map = m->current_map->next;
    } else if (reset && m->current_map != NULL) {
        m->current_map = m->current_map->next != NULL ? m->current_map->next : m->map_list;
    } else {
        m->current_map = m->map_list;
    }

    const char* chosen = m->current_map->string;
    if (srv->forced_map[0] != '\0') {
        chosen = srv->forced_map;
        string_node_t* it;
        DL_FOREACH(m->map_list, it)
        {
            if (strcmp(it->string, srv->forced_map) == 0) {
                m->current_map = it;
                break;
            }
        }
    }
    return chosen;
}

static void reset_all_players(server_t* srv)
{
    const vector3f_t empty   = {0.0f, 0.0f, 0.0f};
    const vector3f_t forward = {1.0f, 0.0f, 0.0f};
    const vector3f_t strafe  = {0.0f, 1.0f, 0.0f};
    const vector3f_t height  = {0.0f, 0.0f, 1.0f};

    srv->protocol.num_team_users[TEAM_A] = 0;
    srv->protocol.num_team_users[TEAM_B] = 0;

    player_t *p, *tmp;
    HASH_ITER(hh, srv->players, p, tmp)
    {
        team_t before = p->team;
        init_player(srv, p, 1, 0, empty, forward, strafe, height);
        if (p->is_bot && (before == TEAM_A || before == TEAM_B)) {
            p->team = before;
            srv->protocol.num_team_users[before]++;
        }
    }
}

/* a spawn range corner that lies off the map is reported (and clamped, for the report) */
static void check_spawn_corner(server_t* srv, const int size[3], int x, int y)
{
    vector3i_t at = {x, y, 1};
    if (valid_pos_v3i(srv, at))
        return;
    int cx = x < 0 ? 0 : (x >= size[0] ? size[0] - 1 : x);
    int cy = y < 0 ? 0 : (y >= size[1] ? size[1] - 1 : y);
    LOG_WARNING("Map '%s': spawn range point %d,%d is off the map, moved to %d,%d", srv->map_name, x, y, cx, cy);
}

static void server_init(server_t* srv,
                        uint32_t  connections,
                        const char* server_name,
                        const char* team1_name,
                        const char* team2_name,
                        const uint8_t team1_color[4],
                        const uint8_t team2_color[4],
                        uint8_t   gamemode,
                        int       reset)
{
    srv->global_timers.update_time      = get_nanos();
    srv->global_timers.last_update_time = srv->global_timers.update_time;

    if (srv->forced_gamemode >= 0) {
        gamemode           = (uint8_t) srv->forced_gamemode;
        srv->forced_gamemode = -1;
    }

    if (!reset) {
        srv->protocol.num_players = 0;
        srv->protocol.max_players = connections < SERVER_MAX_PLAYERS ? (uint8_t) connections : SERVER_MAX_PLAYERS;
    }
    srv->protocol.input_flags = 0;

    if (!reset) {
        const char*   env  = getenv("SP_RAND_SEED");
        unsigned long seed = (env != NULL && env[0] != '\0') ? strtoul(env, NULL, 10) : (unsigned long) time(NULL);
        srv->rand          = seed_rand(seed);
    }

    const char* chosen = pick_map(srv, reset);
    snprintf(srv->map_name, sizeof srv->map_name, "%s", chosen);
    LOG_STATUS("Selecting %s as map", srv->map_name);

    char vxl_path[256];
    char toml_path[256];
    char txt_path[256];
    map_file_path(vxl_path, sizeof vxl_path, srv->map_name, "vxl");
    map_file_path(toml_path, sizeof toml_path, srv->map_name, "toml");
    map_file_path(txt_path, sizeof txt_path, srv->map_name, "txt");
    LOG_STATUS("Loading spawn ranges from map file");

    FILE* probe = fopen(toml_path, "r");
    if (probe == NULL) {
        LOG_ERROR("Map '%s' is not installed: copy its folder from https://github.com/ngspades/maps (maps/%s/) into "
                  "Resources/maps/, or start with --maps-dir <folder>",
                  srv->map_name, srv->map_name);
    } else {
        fclose(probe);
    }

    toml_table_t* parsed = NULL;
    TOMLH_READ_FROM_FILE(parsed, toml_path);

    toml_table_t* map_tab;
    TOMLH_GET_TABLE(parsed, map_tab, "map");

    static const int fog_default[3]  = {128, 232, 255};
    static const int size_default[3] = {512, 512, 64};
    int              fog_color[3];
    int              map_size[3];
    int              limit;
    int              water_on;
    int              water_dmg;
    TOMLH_GET_INT_ARRAY(map_tab, fog_color, "fog_color", 3, fog_default, 1);
    TOMLH_GET_INT_ARRAY(map_tab, map_size, "map_size", 3, size_default, 1);
    TOMLH_GET_INT(map_tab, limit, "capture_limit", srv->capture_limit, 1);
    TOMLH_GET_BOOL(map_tab, water_on, "water_damage_enabled", 0, 1);
    TOMLH_GET_INT(map_tab, water_dmg, "water_damage_per_second", 5, 1);

    toml_table_t *spawn_root, *spawn1, *spawn2;
    TOMLH_GET_TABLE(parsed, spawn_root, "spawnpoints");
    TOMLH_GET_TABLE(spawn_root, spawn1, "team1");
    TOMLH_GET_TABLE(spawn_root, spawn2, "team2");

    static const int start_default[3] = {0, 0, 0};
    static const int end_default[3]   = {10, 10, 0};
    int              a_start[3], a_end[3], b_start[3], b_end[3];
    TOMLH_GET_INT_ARRAY(spawn1, a_start, "start", 3, start_default, 0);
    TOMLH_GET_INT_ARRAY(spawn1, a_end, "end", 3, end_default, 0);
    TOMLH_GET_INT_ARRAY(spawn2, b_start, "start", 3, start_default, 0);
    TOMLH_GET_INT_ARRAY(spawn2, b_end, "end", 3, end_default, 0);

    /* what the codec holds (common/ngmap/ngmap.h): any width and height 1 to
       2048 and any depth 1 to 256; a toml with another size is a typo that
       would otherwise fail deep inside the loader */
    if (map_size[0] < 1 || map_size[0] > NGMAP_MAX_WIDTH || map_size[1] < 1 || map_size[1] > NGMAP_MAX_HEIGHT ||
        map_size[2] < 1 || map_size[2] > NGMAP_MAX_DEPTH)
    {
        LOG_ERROR("Map '%s' has map_size [%d, %d, %d]: width and height are 1 to %d and depth 1 to %d", srv->map_name,
                  map_size[0], map_size[1], map_size[2], NGMAP_MAX_WIDTH, NGMAP_MAX_DEPTH);
        evt_log(NULL, "map", "action=refused why=size name=%s size=%dx%dx%d", srv->map_name, map_size[0],
                map_size[1], map_size[2]);
        toml_free(parsed);
        srv->running = 0;
        return;
    }

    /* the 0.75 wire carries no map size: a client takes every map for the
       classic 512 x 512 x 64 and would read any other as garbage */
    if (profile_is_075() && (map_size[0] != 512 || map_size[1] != 512 || map_size[2] != 64)) {
        LOG_ERROR("Map '%s' is %dx%dx%d: the 0.75 profile plays 512 x 512 x 64 maps only (start without --profile 075 "
                  "for other sizes: protocol 1.0 sends the size)",
                  srv->map_name, map_size[0], map_size[1], map_size[2]);
        evt_log(NULL, "map", "action=refused why=size_075 name=%s size=%dx%dx%d", srv->map_name, map_size[0],
                map_size[1], map_size[2]);
        toml_free(parsed);
        srv->running = 0;
        return;
    }

    if (!map_load(srv, vxl_path, map_size)) {
        toml_free(parsed);
        return;
    }
    map_meta_load(srv, txt_path);

    check_spawn_corner(srv, map_size, a_start[0], a_start[1]);
    check_spawn_corner(srv, map_size, a_end[0], a_end[1]);
    check_spawn_corner(srv, map_size, b_start[0], b_start[1]);
    check_spawn_corner(srv, map_size, b_end[0], b_end[1]);

    if (reset)
        reset_all_players(srv);

    srv->global_ab = 1;
    srv->global_ak = 1;

    protocol_t* pr = &srv->protocol;
    pr->spawns[0].from = (vector3f_t) {(float) a_start[0], (float) a_start[1], (float) a_start[2]};
    pr->spawns[0].to   = (vector3f_t) {(float) a_end[0], (float) a_end[1], (float) a_end[2]};
    pr->spawns[1].from = (vector3f_t) {(float) b_start[0], (float) b_start[1], (float) b_start[2]};
    pr->spawns[1].to   = (vector3f_t) {(float) b_end[0], (float) b_end[1], (float) b_end[2]};

    pr->color_fog.arr[R_CHANNEL] = (uint8_t) fog_color[0];
    pr->color_fog.arr[G_CHANNEL] = (uint8_t) fog_color[1];
    pr->color_fog.arr[B_CHANNEL] = (uint8_t) fog_color[2];
    for (int c = 0; c < 3; c++) {
        static const int chan[3] = {R_CHANNEL, G_CHANNEL, B_CHANNEL};
        pr->color_team[0].arr[chan[c]] = team1_color[chan[c]];
        pr->color_team[1].arr[chan[c]] = team2_color[chan[c]];
    }
    snprintf(pr->name_team[0], sizeof pr->name_team[0], "%s", team1_name);
    snprintf(pr->name_team[1], sizeof pr->name_team[1], "%s", team2_name);

    pr->gamemode.score_limit           = (uint8_t) limit;
    pr->gamemode.water_damage_enabled  = (uint8_t) water_on;
    pr->gamemode.water_damage          = (uint8_t) water_dmg;
    snprintf(srv->server_name, sizeof srv->server_name, "%s", server_name);

    map_meta_apply(srv);
    gamemode_read_map(srv, gamemode, parsed);
    toml_free(parsed);
    gamemode_init(srv, gamemode);

    proto10_objects_map_start(srv);
    heli_map_start(srv);
    srv->forced_map[0] = '\0';

    lagcomp_init(srv);
    spawnprotect_init(srv);
    gameplay_physics_init(srv);
    netguard_init(srv);
    conduct_init(srv);
    escape_watch_init(srv);
    anticheat_init(srv);
    audit_init(srv);
}

void server_reset(server_t* srv)
{
    outfit_map_start();
    if (profile_is_075())
        ext075_map_start(srv);

    player_t *p, *tmp;
    HASH_ITER(hh, srv->players, p, tmp)
    {
        proto10_bridge_light_off(p, "map");
    }
    mount_map_start(srv);

    /* the team colours are kept as bytes in the protocol block; pass them back as they are */
    uint8_t c0[4], c1[4];
    memcpy(c0, srv->protocol.color_team[0].arr, 4);
    memcpy(c1, srv->protocol.color_team[1].arr, 4);
    char n0[sizeof srv->protocol.name_team[0]], n1[sizeof srv->protocol.name_team[1]];
    memcpy(n0, srv->protocol.name_team[0], sizeof n0);
    memcpy(n1, srv->protocol.name_team[1], sizeof n1);
    char title[sizeof srv->server_name];
    memcpy(title, srv->server_name, sizeof title);

    server_init(srv, srv->protocol.max_players, title, n0, n1, c0, c1, gamemode_current(srv)->id, 1);
}

int server_force_map(server_t* srv, const char* name)
{
    if (name == NULL || name[0] == '\0' || strlen(name) >= sizeof srv->forced_map || strchr(name, '/') != NULL ||
        strchr(name, '\\') != NULL)
        return 0;

    char        folder[MAP_NAME_MAX + 1];
    const char* use = name;
    /* never fetch here: this runs on the tick */
    if (map_resolve_alias(name, folder, sizeof folder, 0))
        use = folder;

    char  path[256];
    FILE* f;
    map_file_path(path, sizeof path, use, "vxl");
    if ((f = fopen(path, "rb")) == NULL)
        return 0;
    fclose(f);
    map_file_path(path, sizeof path, use, "toml");
    if ((f = fopen(path, "r")) == NULL)
        return 0;
    fclose(f);

    snprintf(srv->forced_map, sizeof srv->forced_map, "%s", use);
    return 1;
}

/* ------------------------------------------------------------------ */
/* Transport events                                                    */
/* ------------------------------------------------------------------ */

static player_t* player_by_id(server_t* srv, uint8_t id)
{
    player_t* found = NULL;
    HASH_FIND(hh, srv->players, &id, sizeof(uint8_t), found);
    return found;
}

void server_conn_connect(struct server* srv, conn_t* conn, uint32_t connect_data)
{
    if (!netguard_allow(srv, conn)) {
        conn_set_player(conn, CONN_NO_PLAYER);
        conn_disconnect(conn, 0, CONN_CLOSE_NOW);
        return;
    }
    on_new_player_connection(srv, conn, connect_data);
}

void server_conn_receive(struct server* srv, conn_t* conn, const uint8_t* data, size_t len)
{
    uint8_t   id     = conn_player(conn);
    player_t* player = player_by_id(srv, id);
    if (player == NULL) {
        LOG_ERROR("Could not find player with ID %u", (unsigned) id);
        return;
    }
    if (!flood_take(srv, player, FLOOD_PACKET))
        return;
    if (profile_is_075())
        on_packet_received_075(srv, player, data, len);
    else
        proto10_on_packet(srv, player, data, len);
}

void server_conn_closed(struct server* srv, conn_t* conn)
{
    uint8_t id = conn_player(conn);
    if (id == CONN_NO_PLAYER)
        return;
    player_t* player = player_by_id(srv, id);
    if (player == NULL) {
        LOG_ERROR("Server tried to disconnect non existent player!");
        return;
    }

    gamemode_player_out(srv, player);
    plugins_on_leave(srv, player);
    send_player_left(srv, player);

    const vector3f_t empty   = {0.0f, 0.0f, 0.0f};
    const vector3f_t forward = {1.0f, 0.0f, 0.0f};
    const vector3f_t strafe  = {0.0f, 1.0f, 0.0f};
    const vector3f_t height  = {0.0f, 0.0f, 1.0f};
    init_player(srv, player, 0, 1, empty, forward, strafe, height);

    srv->protocol.num_players--;
    srv->protocol.num_team_users[player->team]--;

    int            in_flight = 0;
    grenade_t*     g;
    DL_COUNT(player->grenade, g, in_flight);
    if (in_flight == 0) {
        HASH_DEL(srv->players, player);
        HASH_SORT(srv->players, player_sort);
        free(player);
    }
    bots_on_player_leave(srv);
}

int server_conn_in_use(struct server* srv, const conn_t* conn)
{
    player_t *p, *tmp;
    HASH_ITER(hh, srv->players, p, tmp)
    {
        if (p->conn == conn)
            return 1;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* The tick                                                            */
/* ------------------------------------------------------------------ */

enum { SEC_COUNT = 7, PART_COUNT = 6 };

typedef struct {
    double   physics, bots, mode;
    double   part[PART_COUNT];
    double   total, longest;
    double   max_bots, max_physics, max_net;
    unsigned ticks;
    uint64_t window_start;
} tick_stats_t;

static tick_stats_t stats;

static double ms_between(uint64_t a, uint64_t b)
{
    return (double) (b - a) / 1e6;
}

static void world_update(server_t* srv)
{
    player_t *p, *tmp;
    HASH_ITER(hh, srv->players, p, tmp)
    {
        on_player_update(srv, p);
        if (!is_past_join_screen(p))
            continue;
        uint64_t due = (uint64_t) NANO_IN_SECOND / p->ups;
        if (get_nanos() - p->timers.time_since_last_wu >= due) {
            evt_move(p, p->is_bot ? "bot" : "net");
            if (profile_is_075())
                legacy_send_world_update(srv, p);
            p->timers.time_since_last_wu = get_nanos();
        }
    }
}

static void report_stats(uint64_t now)
{
    double window = (double) (now - stats.window_start) / 1e9;
    size_t peers;
    uint64_t sent;
#ifdef SP_WEB_HOST
    peers = worker_peer_count();
    sent  = worker_sent_bytes();
#else
    peers = server.host != NULL ? server.host->connectedPeers : 0;
    sent  = server.host != NULL ? server.host->totalSentData : 0;
#endif
    double kbps = peers > 0 ? (double) sent / window / 1024.0 / (double) peers : 0.0;
    double n    = stats.ticks > 0 ? (double) stats.ticks : 1.0;

    LOG_INFO("Tick: %u ticks, avg %.2f ms, max %.2f ms (max of: bots %.2f, physics %.2f, network and the rest %.2f); "
             "out %.1f KB/s per client (%zu clients); flood packets dropped %u",
             stats.ticks, stats.total / n, stats.longest, stats.max_bots, stats.max_physics, stats.max_net, kbps,
             peers, flood_dropped_packets());
    LOG_INFO("Tick parts (avg us): physics %.0f, enet %.0f, world update %.0f, bridge %.0f, terrain %.0f, sessions "
             "%.0f, players %.0f, bots %.0f, mode %.0f",
             stats.physics / n * 1e3, stats.part[0] / n * 1e3, stats.part[1] / n * 1e3, stats.part[2] / n * 1e3,
             stats.part[3] / n * 1e3, stats.part[4] / n * 1e3, stats.part[5] / n * 1e3, stats.bots / n * 1e3,
             stats.mode / n * 1e3);
    proto10_netstats_log(window, peers, (uint32_t) sent);

#ifdef SP_WEB_HOST
    worker_sent_reset();
#else
    if (server.host != NULL)
        server.host->totalSentData = 0;
#endif
    memset(&stats, 0, sizeof stats);
    stats.window_start = now;
}

/* one pass of the game; returns how long it took, in real nanoseconds */
static uint64_t run_tick(void)
{
    uint64_t t_begin = get_real_nanos();
    uint64_t sec[SEC_COUNT];

    pthread_mutex_lock(&server_lock);

    /* physics */
    server.global_timers.update_time = get_nanos();
    if (server.global_timers.update_time - server.global_timers.last_update_time >= NANO_60TPS) {
        update_movement_and_grenades(&server);
        server.global_timers.last_update_time = get_nanos();
    }
    uint64_t t_physics = get_real_nanos();

    /* network and the rest */
    sec[0] = t_physics;
#ifdef SP_WEB_HOST
    worker_poll(&server);
#else
    conn_enet_poll(&server);
    online_tick(&server);
#endif
    sec[1] = get_real_nanos();
    world_update(&server);
    sec[2] = get_real_nanos();
    proto10_bridge_tick(&server);
    sec[3] = get_real_nanos();
    proto10_world_tick(&server);
    sky_tick(&server);
    if (profile_is_075()) {
        legacy_world_tick(&server);
        ext075_tick(&server);
    }
    sec[4] = get_real_nanos();
    proto10_session_tick(&server);
    sec[5] = get_real_nanos();
    for_players(&server);
    hostcmd_process_queue(&server);
    rcon_tick(&server);
    if (profile_is_075())
        master075_tick(&server);
    sec[6] = get_real_nanos();

    bots_update(&server);
    uint64_t t_bots = get_real_nanos();

    gamemode_tick(&server);
    escape_watch_tick(&server);
    uint64_t t_end = get_real_nanos();

    pthread_mutex_unlock(&server_lock);

    /* bookkeeping */
    double d_phys = ms_between(t_begin, t_physics);
    double d_net  = ms_between(sec[0], sec[6]);
    double d_bots = ms_between(sec[6], t_bots);
    double d_mode = ms_between(t_bots, t_end);
    double total  = ms_between(t_begin, t_end);

    if (stats.window_start == 0)
        stats.window_start = t_begin;
    stats.ticks++;
    stats.physics += d_phys;
    stats.bots += d_bots;
    stats.mode += d_mode;
    for (int k = 0; k < PART_COUNT; k++)
        stats.part[k] += ms_between(sec[k], sec[k + 1]);
    stats.total += total;
    if (total > stats.longest)
        stats.longest = total;
    if (d_bots > stats.max_bots)
        stats.max_bots = d_bots;
    if (d_phys > stats.max_physics)
        stats.max_physics = d_phys;
    if (d_net > stats.max_net)
        stats.max_net = d_net;

    if (total > 20.0) {
        LOG_INFO("Slow tick: %.1f ms (physics %.1f, enet %.1f, world update %.1f, bridge %.1f, terrain %.1f, "
                 "sessions %.1f, players %.1f, bots %.1f, mode %.1f)",
                 total, d_phys, ms_between(sec[0], sec[1]), ms_between(sec[1], sec[2]), ms_between(sec[2], sec[3]),
                 ms_between(sec[3], sec[4]), ms_between(sec[4], sec[5]), ms_between(sec[5], sec[6]), d_bots, d_mode);
    }
    if (t_end - stats.window_start >= 30ull * NANO_IN_SECOND)
        report_stats(t_end);

    return t_end - t_begin;
}

static uint64_t next_tick_at;

/* How long to sleep after a tick that took tick_ns (0: do not). */
static uint64_t tick_wait(uint64_t tick_ns)
{
    uint64_t period = (uint64_t) ((double) NANO_60TPS / get_time_scale());

    if (get_fast_mode()) {
        static int      started;
        static double   exit_after;
        static uint64_t began, spent, ticks;
        if (!started) {
            const char* e = getenv("SP_EXIT_AFTER");
            exit_after    = e != NULL ? atof(e) : 0.0;
            began         = get_nanos();
            started       = 1;
        }
        spent += tick_ns;
        ticks++;
        fast_tick();
        if (exit_after > 0.0 && (double) (get_nanos() - began) / 1e9 >= exit_after) {
            LOG_INFO("Fast run: %llu ticks, avg %.3f ms a tick", (unsigned long long) ticks,
                     ticks ? (double) spent / (double) ticks / 1e6 : 0.0);
            LOG_INFO("Exiting after %.0f game seconds (SP_EXIT_AFTER)", exit_after);
            server.running = 0;
        }
        return 0;
    }

    next_tick_at += period;
    uint64_t now = get_real_nanos();
    if (now + period < next_tick_at || now > next_tick_at + 100ull * NANO_IN_MILLI) {
        next_tick_at = now;
        return 0;
    }
    return now < next_tick_at ? next_tick_at - now : 0;
}

/* ------------------------------------------------------------------ */
/* Shutdown                                                            */
/* ------------------------------------------------------------------ */

static void free_string_list(string_node_t** list)
{
    string_node_t *it, *tmp;
    DL_FOREACH_SAFE(*list, it, tmp)
    {
        DL_DELETE(*list, it);
        free(it->string);
        free(it);
    }
}

static void shutdown_server(void)
{
    player_t *p, *tmp;
    HASH_ITER(hh, server.players, p, tmp)
    {
        if (p->conn != NULL)
            conn_disconnect(p->conn, REASON_KICKED, CONN_CLOSE_NOW);
    }

    if (profile_is_075())
        master075_stop(&server);
    online_stop();
    rcon_stop();
    plugins_shutdown(&server);
    free_all_commands(&server);
    free_all_players(&server);

    free_string_list(&server.welcome_messages);
    free_string_list(&server.s_map.map_list);
    free_string_list(&server.periodic_messages);

    map_store_free(&server.s_map.map);
    pthread_mutex_destroy(&server_lock);

    printf("\n");
    LOG_STATUS("Exiting");
#ifndef SP_WEB_HOST
    conn_enet_stop();
#endif
}

#ifdef SP_WEB_LOOP
static void web_frame(void)
{
    if (!server.running) {
        emscripten_cancel_main_loop();
        shutdown_server();
        emscripten_force_exit(0);
        return;
    }
    if (!get_fast_mode() && get_real_nanos() < next_tick_at)
        return;
    tick_wait(run_tick());
}
#endif

/* ------------------------------------------------------------------ */
/* Signals                                                             */
/* ------------------------------------------------------------------ */

static void on_signal(int sig)
{
    if (sig == SIGINT) {
#ifdef SP_WEB_HOST
        stop_server();
#else
        handle_sigint();
#endif
    } else if (sig == SIGTERM) {
        stop_server();
    } else {
        LOG_ERROR("Received unhandled signal %d", sig);
    }
}

static void install_signals(void)
{
#ifdef _WIN32
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
#else
    static const struct {
        int         sig;
        const char* name;
    } wanted[] = {{SIGINT, "SIGINT"}, {SIGTERM, "SIGTERM"}};

    for (size_t i = 0; i < sizeof wanted / sizeof wanted[0]; i++) {
        struct sigaction cur;
        if (sigaction(wanted[i].sig, NULL, &cur) == 0 && cur.sa_handler == SIG_IGN)
            continue;
        struct sigaction act;
        memset(&act, 0, sizeof act);
        act.sa_handler = on_signal;
        sigemptyset(&act.sa_mask);
        act.sa_flags = 0;
        if (sigaction(wanted[i].sig, &act, NULL) != 0)
            LOG_ERROR("Unable to set sigaction for %s", wanted[i].name);
    }
#endif
}

/* ------------------------------------------------------------------ */
/* Entry                                                               */
/* ------------------------------------------------------------------ */

static int stdin_is_terminal(void)
{
#ifdef _WIN32
    DWORD mode;
    return GetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), &mode) != 0;
#else
    return isatty(STDIN_FILENO);
#endif
}

void server_start(server_args args, int startup_bots)
{
    server.global_timers.time_since_start = get_nanos();
    LOG_STATUS("Welcome to %s", GAME_SERVER_TITLE);
    LOG_STATUS("Initializing ENet");

    if (enet_initialize() != 0) {
        LOG_ERROR("Failed to initalize ENet");
        exit(EXIT_FAILURE);
    }
    atexit(enet_deinitialize);

    if (pthread_mutex_init(&server_lock, NULL) != 0) {
        LOG_ERROR("Server mutex failed to initialize");
        exit(EXIT_FAILURE);
    }

#ifdef SP_WEB_HOST
    LOG_STATUS("Creating the browser's server (port %u is only its name)", (unsigned) args.port);
    server.host = NULL;
#else
    LOG_STATUS("Creating server at port %u", (unsigned) args.port);
    server.host = conn_enet_start(&server, args.port, args.connections, args.channels, args.in_bandwidth,
                                  args.out_bandwidth);
    if (server.host == NULL) {
        LOG_ERROR("Failed to create server");
        exit(EXIT_FAILURE);
    }
#endif

    server.port = args.port;
    LOG_STATUS("Intializing server");

    server.players         = NULL;
    server.running         = 1;
    server.console_enabled = stdin_is_terminal();

    server.s_map.map_list      = args.map_list;
    server.s_map.map_count     = args.map_count;
    server.s_map.rotation_mode = args.map_rotation_mode;

    server.welcome_messages       = args.welcome_message_list;
    server.welcome_messages_count = args.welcome_message_list_len;
    server.periodic_messages      = args.periodic_message_list;
    server.periodic_message_count = args.periodic_message_list_len;
    server.periodic_delays        = args.periodic_delays;
    server.capture_limit          = args.capture_limit;
    server.forced_gamemode        = -1;
    snprintf(server.preset_name, sizeof server.preset_name, "%s", args.preset_name != NULL ? args.preset_name : "");

    /* plugins' game.command needs the command names before the first map */
    command_populate_all(&server);

    server_init(&server, args.connections, args.server_name, args.team1_name, args.team2_name, args.team1_color.arr,
                args.team2_color.arr, args.gamemode, 0);

    jetpack_init(&server);
    sentry_init(&server);
    bots_init(&server);
    rcon_start(&server);
    online_start(&server);
    if (profile_is_075())
        master075_start(&server);

    if (args.master && !profile_is_075())
        LOG_WARNING("Not announcing on the 0.75 master list: this server speaks protocol 1.0 only");

    server.manager_passwd = args.manager_password;
    server.admin_passwd   = args.admin_password;
    server.mod_passwd     = args.mod_password;
    server.guard_passwd   = args.guard_password;
    server.trusted_passwd = args.trusted_password;

    if (server.running) {
        LOG_STATUS("Server started");
#ifdef SP_SWITCH_HOST
        sd_host_server_started();
#endif
    }

#ifndef SP_WEB_HOST
    rl_catch_signals = 0;
    {
        pthread_t       console;
        pthread_attr_t  attr;
        pthread_attr_init(&attr);
        pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
        pthread_create(&console, &attr, server_console, &server);
        pthread_attr_destroy(&attr);
    }
#endif

    install_signals();
    server_add_startup_bots(startup_bots);

    stats.window_start = 0;
    next_tick_at       = get_real_nanos();

#ifdef SP_WEB_LOOP
    emscripten_set_main_loop(web_frame, 250, 1);
#else
    while (server.running) {
        uint64_t wait = tick_wait(run_tick());
        if (wait > 0) {
            struct timespec ts = {(time_t) (wait / NANO_IN_SECOND), (long) (wait % NANO_IN_SECOND)};
            nanosleep(&ts, NULL);
        }
    }
    shutdown_server();
#endif
}
