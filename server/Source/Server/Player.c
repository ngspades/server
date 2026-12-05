/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

/* Player lifecycle: connecting, resetting, spawning, the per-tick movement and
 * weapon bookkeeping, and the ban list. */

#include <Server/Player.h>

#include <Server/Bots.h>
#include <Server/Classes.h>
#include <Server/Conduct.h>
#include <Server/EventLog.h>
#include <Server/Gamemodes/Gamemode.h>
#include <Server/Grenade.h>
#include <Server/HostPackets.h>
#include <Server/LagComp.h>
#include <Server/Legacy/Wire075.h>
#include <Server/MapMeta/MapMeta.h>
#include <Server/MapStore.h>
#include <Server/Packets/Packets.h>
#include <Server/ParseConvert.h>
#include <Server/Plugins.h>
#include <Server/Profile.h>
#include <Server/Proto10/Bridge.h>
#include <Server/Proto10/Entities.h>
#include <Server/Proto10/Jetpack.h>
#include <Server/Proto10/Mount.h>
#include <Server/Proto10/Rockets.h>
#include <Server/Proto10/Session.h>
#include <Server/Proto10/World.h>
#include <Server/SpawnProtect.h>
#include <Server/Structs/PlayerStruct.h>
#include <Server/Structs/ServerStruct.h>
#include <Util/Alloc.h>
#include <Util/Checks/PlayerChecks.h>
#include <Util/Checks/PositionChecks.h>
#include <Util/Checks/TimeChecks.h>
#include <Util/DataDir.h>
#include <Util/Enums.h>
#include <Util/Log.h>
#include <Util/Nanos.h>
#include <Util/Notice.h>
#include <Util/Physics.h>
#include <Util/Queue.h>
#include <Util/Weapon.h>
#include <enet/enet.h>
#include <json-c/json.h>
#include <json-c/json_util.h>
#include <math.h>
#include <modes/modes.h>
#include <classes/classes.h>
#include <proto10/codec.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <uthash/uthash.h>
#include <uthash/utlist.h>

#define DRY_SPOT_TRIES      32
#define RING_RADIUS_LIMIT   128
#define MAP_POINT_TRIES     8
#define NO_FREE_ID          0xFF

/* z grows downward, so a body standing on a floor cell sits this far above it */
#define BODY_ABOVE_FLOOR 2.4f

static const vector3f_t ZERO3 = {0.0f, 0.0f, 0.0f};

/* ------------------------------------------------------------------ ids, hash */

static int id_in_use(server_t* server, uint8_t id)
{
    player_t* holder = NULL;
    HASH_FIND(hh, server->players, &id, sizeof(uint8_t), holder);
    return holder != NULL;
}

/* Hands out the lowest unused slot, or NO_FREE_ID when the server is full. */
static uint8_t take_free_id(server_t* server)
{
    int limit = server->protocol.max_players;
    if (server->protocol.num_players == limit) {
        return NO_FREE_ID;
    }
    int id = 0;
    while (id < limit && id_in_use(server, (uint8_t) id)) {
        id++;
    }
    if (id >= limit) {
        return NO_FREE_ID;
    }
    server->protocol.num_players++;
    return (uint8_t) id;
}

int player_sort(player_t* a, player_t* b)
{
    if (a->id == b->id) {
        return 0;
    }
    return a->id < b->id ? -1 : 1;
}

static void drop_map_queue(player_t* player)
{
    queue_t *entry, *following;
    DL_FOREACH_SAFE(player->map_queue, entry, following)
    {
        DL_DELETE(player->map_queue, entry);
        free(entry->block);
        free(entry);
    }
    player->map_queue = NULL;
}

void free_all_players(server_t* server)
{
    player_t *cur, *nxt;
    HASH_ITER(hh, server->players, cur, nxt)
    {
        HASH_DEL(server->players, cur);
        drop_map_queue(cur);
        free(cur);
    }
}

/* ------------------------------------------------------------------ movement */

/* Which of the special movement modes the rules give this player right now. */
static void refresh_mode_flags(player_t* player, unsigned rules, uint64_t now)
{
    int leap_cooled = now >= player->zombie_leap_ready;
    int slow_active = now < player->zombie_slow_until;

    player->high_jump = (rules & GM_RULE_HIGH_JUMP) && leap_cooled;
    player->fast      = (rules & GM_RULE_FAST) != 0;
    player->slowed    = player->fast && slow_active;
}

/* A charged leap forces a jump; only the high-jump rule turns it into a real
 * leap and starts the cooldown. Everything is also written to the event log. */
static void settle_leap(player_t* player, unsigned rules, uint64_t now)
{
    if (!player->leap_charge) {
        return;
    }
    player->jumping = 1;
    double charge = (double) game_zombie_leap_charge(player->leap_charge);

    if (!player->high_jump) {
        double remaining = 0.0;
        if (player->zombie_leap_ready > now) {
            remaining = (double) (player->zombie_leap_ready - now) / NANO_IN_SECOND;
        }
        evt_log(player,
                "zombie",
                "action=leap_refused why=%s charge=%.2f ready_in=%.2f",
                (rules & GM_RULE_HIGH_JUMP) ? "cooldown" : "rules",
                charge,
                remaining);
        return;
    }

    uint64_t wait = (uint64_t) ((GAME_ZOMBIE_LEAP_COOLDOWN - GAME_ZOMBIE_LEAP_SLACK) * (float) NANO_IN_SECOND);
    player->zombie_leap_ready = now + wait;
    evt_log(player, "zombie", "action=leap_used charge=%.2f ready_in=%.2f", charge, (double) wait / NANO_IN_SECOND);
}

/* Runs the physics step and everything that reacts to it. */
static void advance_body(server_t* server, player_t* player, unsigned rules, uint8_t was_thrusting, float fuel_before)
{
    int  took_off = player->jumping && !player->flying;
    long hurt     = physics_move_player(server, player, &server->physics);

    if (took_off) {
        proto10_bridge_jump(server, player);
    }
    if (rules & GM_RULE_NO_FALL) {
        hurt = 0;
    }
    jetpack_after_move(server, player, was_thrusting, fuel_before);

    if (hurt > 0) {
        send_set_hp(server, player, player, hurt, 0, 4, 5, 0, ZERO3);
    }
}

/* Standing in water hurts once per second on maps that enable it. */
static void water_tick(server_t* server, player_t* player, uint64_t now)
{
    if (!server->protocol.gamemode.water_damage_enabled || !player->wade || !player->alive) {
        return;
    }
    if (now - player->timers.since_last_water_damage < NANO_IN_SECOND) {
        return;
    }
    send_set_hp(server, player, player, server->protocol.gamemode.water_damage, 0, 4, 5, 0, ZERO3);
    player->timers.since_last_water_damage = now;
}

static void step_movement(server_t* server, player_t* player)
{
    uint8_t  was_thrusting = player->jetpack_thrusting;
    float    fuel_before   = player->jetpack_fuel;
    unsigned rules         = gamemode_player_rules(server, player);
    uint64_t now           = get_nanos();

    refresh_mode_flags(player, rules, now);
    classes_movement(server, player);
    settle_leap(player, rules, now);
    advance_body(server, player, rules, was_thrusting, fuel_before);
    water_tick(server, player, now);
}

/* Time bookkeeping for the physics: total clock and a clamped step. */
static void refresh_physics_clock(server_t* server)
{
    global_timers_t* gt = &server->global_timers;
    server->physics.ftotclk = (float) ((double) (gt->update_time - gt->time_since_start) / 1e9);

    float dt = (float) ((double) (gt->update_time - gt->last_update_time) / 1e9);
    if (dt > 0.05f) {
        dt = 0.05f; /* never let a stall turn into one huge (lethal) step */
    }
    server->physics.fsynctics = dt;
}

void update_movement_and_grenades(server_t* server)
{
    refresh_physics_clock(server);

    player_t *cur, *nxt;
    HASH_ITER(hh, server->players, cur, nxt)
    {
        /* a seated player skips physics entirely */
        if (cur->state == STATE_READY && !mount_player_step(server, cur)) {
            step_movement(server, cur);
        }
        /* this can free cur, which is why the iteration is the safe kind */
        handle_grenade(server, cur);
    }
}

/* Moves the player to (x, y, z) as the new last legit spot if it is free. */
static int unstick_at(server_t* server, player_t* player, float x, float y, float z)
{
    if (!valid_player_pos(server, player, x, y, z)) {
        return 0;
    }
    vector3f_t* anchor = &player->movement.prev_legit_pos;
    anchor->x          = x;
    anchor->y          = y;
    anchor->z          = z;
    player->movement.position = *anchor;
    return 1;
}

uint8_t get_player_unstuck(server_t* server, player_t* player)
{
    vector3f_t home = player->movement.prev_legit_pos;
    for (float z = home.z - 1; z <= home.z + 1; z++) {
        if (unstick_at(server, player, home.x, home.y, z)) {
            return 1;
        }
        for (float x = home.x - 1; x <= home.x + 1; x++) {
            for (float y = home.y - 1; y <= home.y + 1; y++) {
                if (unstick_at(server, player, x, y, z)) {
                    return 1;
                }
            }
        }
    }
    return 0;
}

uint8_t is_water_column(server_t* server, uint16_t x, uint16_t y)
{
    map_store_t* map = &server->s_map.map;
    int          inside = x < map->size_x && y < map->size_y;
    if (!inside) {
        return 0;
    }
    /* the lowest layer is the water plane: solid in the data, passable in physics */
    return map_top(map, x, y) >= map->size_z - 1;
}

/* ------------------------------------------------------------------ spawning */

/* A floor cell at z+1 with three free cells stacked above it. */
static int spawn_cell_ok(map_store_t* map, int x, int y, int z, int allow_water)
{
    int floor_z = z + 1;
    if (!allow_water && floor_z >= map->size_z - 1) {
        return 0;
    }
    if (!map_solid(map, x, y, floor_z)) {
        return 0;
    }
    for (int above = 0; above < 3; above++) {
        if (map_solid(map, x, y, z - above)) {
            return 0;
        }
    }
    return 1;
}

/* Walks z from `from` towards `limit` (exclusive of nothing past it) and returns
 * the first usable cell, or -1. */
static int scan_column(map_store_t* map, int ix, int iy, int from, int limit, int step, int allow_water)
{
    for (int z = from; step > 0 ? z < limit : z >= limit; z += step) {
        if (spawn_cell_ok(map, ix, iy, z, allow_water)) {
            return z;
        }
    }
    return -1;
}

/* Finds a standing height in column (x, y): first downwards from start_z, then
 * back up from it. */
static int find_spawn_z(server_t* server, float x, float y, float start_z, int allow_water, float* z_out)
{
    map_store_t* map = &server->s_map.map;
    if (x < 0 || y < 0 || x >= map->size_x || y >= map->size_y) {
        return 0;
    }
    int begin = start_z < 0 ? 0 : (int) (uint16_t) start_z;
    int col_x = (int) x;
    int col_y = (int) y;

    int hit = scan_column(map, col_x, col_y, begin, map->size_z, 1, allow_water);
    if (hit < 0) {
        hit = scan_column(map, col_x, col_y, begin, 1, -1, allow_water);
    }
    if (hit < 0) {
        return 0;
    }
    *z_out = (float) hit - BODY_ABOVE_FLOOR;
    return 1;
}

uint8_t player_spawn_near(server_t* server, float x, float y, float z, vector3f_t* out)
{
    for (int ring = 1; ring <= 6; ring++) {
        int samples = 8 * ring;
        for (int k = 0; k < samples; k++) {
            double theta = 2.0 * M_PI * k / samples;
            float  cx    = floorf((float) (x + cos(theta) * ring)) + 0.5f;
            float  cy    = floorf((float) (y + sin(theta) * ring)) + 0.5f;
            float  height;
            if (!find_spawn_z(server, cx, cy, z, 0, &height)) {
                continue;
            }
            if (fabsf(height - z) > 3.0f) {
                continue;
            }
            *out = (vector3f_t){cx, cy, height};
            return 1;
        }
    }
    return 0;
}

uint8_t player_spawn_on_point(server_t* server, vector3f_t point, vector3f_t* out)
{
    if (point.x < 0 || point.y < 0) {
        return 0;
    }
    float height;
    if (!find_spawn_z(server, point.x, point.y, point.z - 1, 0, &height)) {
        return 0;
    }
    *out = (vector3f_t){point.x, point.y, height};
    return 1;
}

/* Unit vector (x, y) of a horizontal direction, defaulting to +x when it is
 * too short to mean anything. */
static void unit_heading(vector3f_t dir, float* ux, float* uy)
{
    float len = sqrtf(dir.x * dir.x + dir.y * dir.y);
    if (len > 0.1f) {
        *ux = dir.x / len;
        *uy = dir.y / len;
    } else {
        *ux = 1.0f;
        *uy = 0.0f;
    }
}

/* Tutorial feature: appear a few cells in front of the player that was chosen. */
static int spawn_beside(server_t* server, player_t* player)
{
    if (!player->spawn_beside) {
        return 0;
    }
    uint8_t   mate_id = (uint8_t) (player->spawn_beside - 1);
    player_t* mate    = NULL;
    HASH_FIND(hh, server->players, &mate_id, sizeof(uint8_t), mate);
    if (mate == NULL || mate->state != STATE_READY || !mate->alive) {
        return 0;
    }

    float ux, uy;
    unit_heading(mate->movement.forward_orientation, &ux, &uy);

    vector3f_t anchor = mate->movement.position;
    vector3f_t spot;
    if (!player_spawn_near(server, anchor.x + ux * 6.0f, anchor.y + uy * 6.0f, anchor.z, &spot)) {
        return 0;
    }
    player->movement.velocity = ZERO3;
    player->movement.position = spot;
    return 1;
}

/* Stage 1: spawn points the map author listed. */
static int rect_try_map_points(server_t* server, player_t* player, int team_index)
{
    for (int attempt = 1; attempt <= MAP_POINT_TRIES; attempt++) {
        vector3f_t listed, ground;
        if (!map_meta_spawn(server, team_index, &listed)) {
            return 0;
        }
        if (player_spawn_on_point(server, listed, &ground)) {
            player->movement.position = ground;
            return 1;
        }
        if (attempt == MAP_POINT_TRIES) {
            evt_log(player, "spawn_search", "src=map_points why=no-dry-point fallback=rect");
        }
    }
    return 0;
}

/* Stage 2: random dry spots inside the rectangle. (px, py, pz) ends up holding
 * the last random draw whether or not it worked. */
static int rect_try_random(server_t* server, player_t* player, quad3d_t rect, float* px, float* py, float* pz)
{
    float span_x = rect.to.x - rect.from.x;
    float span_y = rect.to.y - rect.from.y;
    float span_z = rect.to.z - rect.from.z;

    for (int tries = 0; tries < DRY_SPOT_TRIES; tries++) {
        *px = rect.from.x + span_x * (float) gen_rand(&server->rand) + 0.5f;
        *py = rect.from.y + span_y * (float) gen_rand(&server->rand) + 0.5f;
        *pz = rect.from.z + span_z * (float) gen_rand(&server->rand);
        float ground;
        if (find_spawn_z(server, *px, *py, *pz, 0, &ground)) {
            player->movement.position.x = *px;
            player->movement.position.y = *py;
            player->movement.position.z = ground;
            return 1;
        }
    }
    return 0;
}

/* Stage 3: growing rings around the centre of the rectangle. */
static int rect_try_rings(server_t* server, player_t* player, quad3d_t rect)
{
    float cx = rect.from.x + (rect.to.x - rect.from.x) / 2 + 0.5f;
    float cy = rect.from.y + (rect.to.y - rect.from.y) / 2 + 0.5f;

    for (int radius = 2; radius <= RING_RADIUS_LIMIT; radius += 2) {
        int points = 8 + radius;
        for (int n = 0; n < points; n++) {
            double theta = 2.0 * M_PI * n / points;
            float  qx    = cx + (float) cos(theta) * radius;
            float  qy    = cy + (float) sin(theta) * radius;
            float  ground;
            if (!find_spawn_z(server, qx, qy, rect.from.z, 0, &ground)) {
                continue;
            }
            player->movement.position.x = qx;
            player->movement.position.y = qy;
            player->movement.position.z = ground;
            evt_log(player, "spawn_search", "dry=ring r=%d rect_center=%.1f,%.1f", radius, (double) cx, (double) cy);
            return 1;
        }
    }
    return 0;
}

static void spawn_from_rect(server_t* server, player_t* player)
{
    int      team_index = player->spawn_rect_override ? (player->team ^ 1) : player->team;
    quad3d_t rect       = server->protocol.spawns[team_index & 1];

    player->movement.velocity            = ZERO3;
    player->movement.forward_orientation = ZERO3;

    if (rect_try_map_points(server, player, team_index)) {
        return;
    }

    float lx = 0, ly = 0, lz = 0;
    if (rect_try_random(server, player, rect, &lx, &ly, &lz)) {
        return;
    }
    if (rect_try_rings(server, player, rect)) {
        return;
    }

    /* last resort: accept water, otherwise the very top of the map */
    float ground;
    player->movement.position.x = lx;
    player->movement.position.y = ly;
    if (!find_spawn_z(server, lx, ly, lz, 1, &ground)) {
        player->movement.position.z = -BODY_ABOVE_FLOOR;
        return;
    }
    player->movement.position.z = ground;
    evt_log(player, "spawn_search", "dry=none water=accepted");
}

void set_player_respawn_point(server_t* server, player_t* player)
{
    if (player->team == TEAM_SPECTATOR || plugins_on_spawn_point(server, player)) {
        return;
    }
    if (gamemode_spawn_point(server, player)) {
        player->movement.velocity = ZERO3;
        return;
    }
    if (!spawn_beside(server, player)) {
        spawn_from_rect(server, player);
    }
}

void player_face_objective(server_t* server, player_t* player)
{
    if (player->team != TEAM_A && player->team != TEAM_B) {
        return;
    }
    float from_x = player->movement.position.x;
    float from_y = player->movement.position.y;
    float to_x   = from_x;
    float to_y   = from_y;
    gamemode_spawn_facing(server, player, &to_x, &to_y);

    float      gap_x = to_x - from_x;
    float      gap_y = to_y - from_y;
    float      dist  = sqrtf(gap_x * gap_x + gap_y * gap_y);
    vector3f_t look  = {player->team == TEAM_A ? 1.0f : -1.0f, 0.0f, 0.0f};
    if (dist > 0.5f) {
        look = (vector3f_t){gap_x / dist, gap_y / dist, 0.0f};
    }
    physics_reorient_player(player, &look);
    evt_log(player,
            "spawn_face",
            "at=%.1f,%.1f to=%.1f,%.1f",
            (double) from_x,
            (double) from_y,
            (double) to_x,
            (double) to_y);
}

void player_restock(server_t* server, player_t* player)
{
    int no_blocks = (gamemode_player_rules(server, player) & GM_RULE_NO_BLOCK) != 0;

    player->hp       = 100;
    player->grenades = (uint8_t) classes_grenades(server, player);
    player->blocks   = no_blocks ? 0 : (uint16_t) classes_blocks_max(server, player);
    proto10_bridge_wallet(server, player);
    set_default_player_ammo_reserve(player);
    classes_restock(server, player);
    const char* note[1] = {"restock"};
    proto10_bridge_generic(server, player, 1, note);
}

/* ------------------------------------------------------------------ init, respawn */

#define ROLE_SLOTS 5

/* The password that unlocks the n-th role, in the order of the role table. */
static const char** role_secret(server_t* server, int n)
{
    switch (n) {
        case 0:  return &server->manager_passwd;
        case 1:  return &server->admin_passwd;
        case 2:  return &server->mod_passwd;
        case 3:  return &server->guard_passwd;
        default: return &server->trusted_passwd;
    }
}

static void assign_roles(server_t* server, player_t* player)
{
    static const char* const names[ROLE_SLOTS] = {"manager", "admin", "mod", "guard", "trusted"};
    for (int n = 0; n < ROLE_SLOTS; n++) {
        permissions_t* role = &player->role_list[n];
        snprintf(role->access_level, sizeof role->access_level, "%s", names[n]);
        role->access_password   = role_secret(server, n);
        role->perm_level_offset = (uint8_t) (ROLE_SLOTS - 1 - n); /* manager is the top bit */
    }
}

/* Position, orientation and input go back to a neutral state. */
static void clear_kinematics(player_t*  player,
                             vector3f_t origin,
                             vector3f_t fwd,
                             vector3f_t strafe,
                             vector3f_t down)
{
    player->ups   = 60;
    player->input = 0;

    player->movement.eye_pos             = origin;
    player->movement.position            = origin;
    player->movement.velocity            = origin;
    player->movement.forward_orientation = fwd;
    player->movement.strafe_orientation  = strafe;
    player->movement.height_orientation  = down;
}

/* Held keys and buttons all released. */
static void release_controls(player_t* player)
{
    player->move_forward = player->move_backwards = 0;
    player->move_left    = player->move_right     = 0;
    player->jumping      = player->crouching      = 0;
    player->sneaking     = player->sprinting      = 0;
    player->primary_fire = player->secondary_fire = 0;
}

static void clear_timers(timers_t* t)
{
#define ZERO_TIMER(field) (t->field = 0)
    ZERO_TIMER(since_last_base_enter);
    ZERO_TIMER(since_last_base_enter_restock);
    ZERO_TIMER(since_last_3block_dest);
    ZERO_TIMER(since_last_block_dest);
    ZERO_TIMER(since_last_block_plac);
    ZERO_TIMER(since_last_grenade_thrown);
    ZERO_TIMER(since_last_shot);
    ZERO_TIMER(time_since_last_wu);
    ZERO_TIMER(since_last_weapon_input);
    ZERO_TIMER(since_last_intel_tent_check);
    ZERO_TIMER(since_last_water_damage);
#undef ZERO_TIMER
}

/* Class, client identity and per-life counters. */
static void clear_life_state(server_t* server, player_t* player)
{
    player->class_speed   = 1.0f;
    player->class_sprint  = 0;
    player->class_water   = 0;
    player->jump_velocity = -0.36f;
    player->fall_dist     = 0;
    player->has_intel     = 0;
    player->hurt_at       = 0;
    player->reloading     = 0;

    player->squad      = 0;
    player->squad_team = TEAM_SPECTATOR;

    player->client           = ' ';
    player->version_major    = player->version_minor = player->version_revision = 0;
    player->welcome_sent     = 0;
    player->next_shot_invalid = 0;

    player->periodic_delay_index     = 0;
    player->current_periodic_message = server->periodic_messages;
}

static void clear_session_stats(player_t* player)
{
    player->kills  = player->deaths = player->assists = 0;
    player->score  = player->captures = player->shots = player->hits = player->blocks_placed = 0;
    player->flank_stage = 0;
    player->flank_x     = 0;
    player->flank_y     = 0;
}

/* Frees the grenades a player still has in flight, telling the 1.0 clients. */
static void discard_live_grenades(server_t* server, player_t* player)
{
    grenade_t *g, *after;
    DL_FOREACH_SAFE(player->grenade, g, after)
    {
        proto10_entities_grenade_removed(server, player, g);
        DL_DELETE(player->grenade, g);
        free(g);
    }
}

void init_player(server_t*  server,
                 player_t*  player,
                 uint8_t    reset,
                 uint8_t    disconnect,
                 vector3f_t empty,
                 vector3f_t forward,
                 vector3f_t strafe,
                 vector3f_t height)
{
    int fresh_slot = reset == 0;

    if (fresh_slot) {
        player->state = STATE_DISCONNECTED;
    }
    drop_map_queue(player);
    clear_kinematics(player, empty, forward, strafe, height);

    if (fresh_slot && disconnect == 0) {
        assign_roles(server, player);
        player->grenade = NULL;
    }

    player->airborne  = 0;
    player->wade      = 0;
    player->lastclimb = 0;
    release_controls(player);

    player->can_build          = 1;
    player->allow_killing      = 1;
    player->allow_team_killing = 0;
    player->muted              = 0;
    player->team               = TEAM_SPECTATOR;

    clear_timers(&player->timers);

    player->hp       = 100;
    player->blocks   = 50;
    player->grenades = 3;
    if (fresh_slot) {
        player->klass = GAME_CLASS_COMMANDO; /* the class survives a map change */
    }
    clear_life_state(server, player);

    if (fresh_slot) {
        player->permissions = 0;
    } else if (reset == 1) {
        discard_live_grenades(server, player);
    }

    player->is_invisible   = 0;
    player->alt_weapon     = 255;
    player->gun_slot       = 0;
    player->flying         = 0;
    player->fly_up         = 0;
    player->p10_input_prev = 0;
    player->move_scale     = 1.0f;
    clear_session_stats(player);

    player->mount_entity  = P10_NO_OWNER;
    player->mount_seat    = 0;
    player->mount_vehicle = 0;

    /* A map reset keeps names: humans send "join" again and bots never get a
     * second one. */
    if (fresh_slot) {
        memset(player->name, 0, PLAYER_NAME_STRLEN + 1);
    }
    memset(player->os_info, 0, sizeof player->os_info);
}

void send_respawn(server_t* server, player_t* respawn_player)
{
    proto10_bridge_light_off(respawn_player, "spawn");
    respawn_player->state = STATE_READY;
    /* the body is re-sent every time: someone who never left the world (the
       arena countdown) would not look like a state change to the bridge diff */
    proto10_bridge_body_recreate(respawn_player);
    if (!profile_is_075()) {
        return;
    }
    legacy_send_respawn(server, respawn_player);
}

/* Every spawn starts a fresh life. */
static void spawn_reset(server_t* server, player_t* player)
{
    player->hp        = 100;
    player->fall_dist = 0;
    player->grenades  = 3;
    player->blocks    = 50;
    player->item      = TOOL_GUN;
    player->input     = 0;
    release_controls(player);
    player->alive     = 1;
    player->reloading = 0;
    set_default_player_ammo(player);
    set_default_player_pellets(player);
    player->flank_stage = 0;
    player->tool_color  = server->protocol.color_team[player->team & 1];
    classes_on_spawn(server, player);
    if (gamemode_player_rules(server, player) & GM_RULE_NO_BLOCK) {
        player->blocks = 0;
    }
}

/* ------------------------------------------------------------------ state machine */

static uint8_t lighter_team(server_t* server)
{
    int on_a = server->protocol.num_team_users[TEAM_A];
    int on_b = server->protocol.num_team_users[TEAM_B];
    return on_a <= on_b ? TEAM_A : TEAM_B;
}

static void bot_joins(server_t* server, player_t* player)
{
    if (player->team != TEAM_A && player->team != TEAM_B) {
        player->team = lighter_team(server);
    }
    uint8_t choice = (uint8_t) player->team;
    if (plugins_on_join(server, player, &choice) && choice != TEAM_SPECTATOR) {
        player->team = choice;
    }
    set_default_player_ammo(player);
    player->state = STATE_SPAWNING;
    LOG_INFO("Bot %s (#%d) picked team %d", player->name, player->id, (int) player->team);
}

static void spawn_player(server_t* server, player_t* player)
{
    if (player->team != TEAM_SPECTATOR) {
        spawn_reset(server, player);
    }
    set_player_respawn_point(server, player);
    player_face_objective(server, player);
    jetpack_on_spawn(server, player);
    spawnprotect_on_spawn(player);
    send_respawn(server, player);
    /* sent after Create: the client reads its own spawn figure off the wallet */
    proto10_bridge_wallet(server, player);
    if (!player->is_bot) {
        bots_on_player_join(server); /* autofill frees a slot for the human */
    }
    LOG_INFO("Player %s (#%d) spawning at: %f %f %f",
             player->name,
             player->id,
             (double) player->movement.position.x,
             (double) player->movement.position.y,
             (double) player->movement.position.z);
    evt_spawn(player);
    if (player->team != TEAM_SPECTATOR) {
        plugins_on_spawn(server, player);
    }
}

/* Protocol 1.0 players get their own update first. Returns nonzero when the
 * rest of the state machine must not run this tick. */
static int proto10_front(server_t* server, player_t* player)
{
    if (player->protocol != PROTOCOL_10) {
        return 0;
    }
    proto10_update(server, player);
    if (proto10_world_player_update(server, player)) {
        return 1; /* map was reset, the player fetches it again */
    }
    return player->state == STATE_PROTO10; /* still handshaking or loading the map */
}

static int respawn_wait_over(server_t* server, player_t* player)
{
    uint64_t waited = get_game_seconds() - player->timers.start_of_respawn_wait;
    return waited >= player->respawn_time && gamemode_allows_respawn(server, player);
}

void on_player_update(server_t* server, player_t* player)
{
    if (proto10_front(server, player) || legacy_join_update(server, player)) {
        return;
    }

    if (player->state == STATE_STARTING_MAP) {
        player->state = STATE_JOINING;
    } else if (player->state == STATE_JOINING) {
        if (player->is_bot) { /* people leave this state by choosing a team */
            bot_joins(server, player);
        }
    } else if (player->state == STATE_SPAWNING) {
        spawn_player(server, player);
    } else if (player->state == STATE_WAITING_FOR_RESPAWN) {
        if (respawn_wait_over(server, player)) {
            player->state = STATE_SPAWNING;
        }
    }
}

/* ------------------------------------------------------------------ addresses and bans */

void player_address(const player_t* player, char* out, size_t size)
{
    const conn_t* link = player->conn;
    if (link != NULL && link->address[0] != '\0') {
        snprintf(out, size, "%s", link->address);
        return;
    }
    char dotted[24];
    format_ip_to_str(dotted, player->ip);
    snprintf(out, size, "%s", dotted);
}

struct json_object* bans_open(struct json_object** array)
{
    struct json_object* root = json_object_from_file(data_bans_file());
    if (root != NULL && !json_object_is_type(root, json_type_object)) {
        json_object_put(root);
        root = NULL;
    }
    if (root == NULL) {
        root = json_object_new_object();
    }

    struct json_object* list = NULL;
    int                 usable = json_object_object_get_ex(root, "Bans", &list) && json_object_is_type(list, json_type_array);
    if (!usable) {
        list = json_object_new_array();
        json_object_object_add(root, "Bans", list);
    }
    *array = list;
    return root;
}

static const char* json_text(struct json_object* entry, const char* key, const char* fallback)
{
    struct json_object* field = NULL;
    int                 found = json_object_object_get_ex(entry, key, &field);
    if (!found || !json_object_is_type(field, json_type_string)) {
        return fallback;
    }
    return json_object_get_string(field);
}

static void parse_ban_ip(const char* text, ip_t* out)
{
    char scratch[64];
    memset(out, 0, sizeof *out);
    snprintf(scratch, sizeof scratch, "%s", text);
    format_str_to_ip(scratch, out);
}

/* Does this ban entry apply to the connecting address? IPv6 peers are compared
 * to the stored prefix text, IPv4 ones against the listed range. */
static int ban_entry_applies(struct json_object* entry, ip_t host, int v6, const char* prefix)
{
    const char* listed_text = json_text(entry, "IP", "0.0.0.0");
    if (v6) {
        return strcmp(listed_text, prefix) == 0;
    }
    ip_t range_start, range_end, listed;
    parse_ban_ip(json_text(entry, "start of range", "0.0.0.0"), &range_start);
    parse_ban_ip(json_text(entry, "end of range", "0.0.0.0"), &range_end);
    parse_ban_ip(listed_text, &listed);
    return ip_in_range(host, listed, range_start, range_end);
}

/* A ban with a time of 0 (or none) never lapses; otherwise it lasts until that
 * many minutes since start. */
static int ban_has_lapsed(struct json_object* entry)
{
    struct json_object* stamp = NULL;
    double              limit = 0;
    if (json_object_object_get_ex(entry, "Time", &stamp)) {
        limit = json_object_get_double(stamp);
    }
    long double elapsed = (long double) (get_nanos() / NANO_IN_MINUTE);
    return limit != 0 && elapsed > (long double) limit;
}

int player_banned(const conn_t* conn)
{
    char prefix[64];
    int  v6 = conn_ipv6_prefix(conn->address, prefix, sizeof prefix) != 0;

    struct json_object* list = NULL;
    struct json_object* root = bans_open(&list);
    const char*         file = data_bans_file();
    if (access(file, F_OK) != 0) {
        json_object_to_file(file, root); /* the first connection creates it */
    }

    ip_t host;
    memset(&host, 0, sizeof host);
    memcpy(host.ip, conn->ip4, 4);
    host.cidr = 24;

    int    banned = 0;
    size_t slot   = 0;
    while (!banned && slot < json_object_array_length(list)) {
        struct json_object* entry = json_object_array_get_idx(list, slot);
        int relevant = entry != NULL && json_object_is_type(entry, json_type_object) &&
                       ban_entry_applies(entry, host, v6, prefix);
        if (!relevant) {
            slot++;
            continue;
        }
        if (ban_has_lapsed(entry)) {
            /* drop it and rewrite the file; the next entry now sits in this slot */
            json_object_array_del_idx(list, slot, 1);
            json_object_to_file(file, root);
            continue;
        }
        LOG_WARNING("Banned user %s tried to join with IP: %s Banned for: %s",
                    json_text(entry, "Name", "Deuce"),
                    conn->address,
                    json_text(entry, "Reason", "None"));
        banned = 1;
    }
    json_object_put(root);
    return banned;
}

/* ------------------------------------------------------------------ connecting */

/* How many connections may sit between "connected" and "in the game" at once. */
static int half_open_cap(server_t* server)
{
    int quarter = server->protocol.max_players / 4;
    return quarter > 4 ? quarter : 4;
}

static int is_half_open(const player_t* p)
{
    if (p->conn == NULL || p->is_bot) {
        return 0;
    }
    if (p->protocol == PROTOCOL_10) {
        return p->p10_state != P10_STATE_GAME && p->p10_state != P10_STATE_CLOSING;
    }
    return p->welcome_sent == 0;
}

static int half_open_count(server_t* server)
{
    int       total = 0;
    player_t *cur, *nxt;
    HASH_ITER(hh, server->players, cur, nxt)
    {
        total += is_half_open(cur);
    }
    return total;
}

/* The 1.0 handshake with the earliest deadline, if any. */
static player_t* half_open_oldest(server_t* server)
{
    player_t* oldest = NULL;
    player_t *cur, *nxt;
    HASH_ITER(hh, server->players, cur, nxt)
    {
        int candidate = cur->conn != NULL && cur->protocol == PROTOCOL_10 && proto10_in_handshake(cur);
        if (candidate && (oldest == NULL || cur->p10_deadline < oldest->p10_deadline)) {
            oldest = cur;
        }
    }
    return oldest;
}

/* Maps the connect word to a protocol, or refuses the connection. */
static int negotiate_protocol(conn_t* conn, uint32_t connect_data, uint8_t* protocol)
{
    int ok;
    if (profile_is_075()) {
        ok        = connect_data == VERSION_0_75 || connect_data == VERSION_0_76;
        *protocol = PROTOCOL_075;
    } else {
        ok        = connect_data == P10_CONNECT_MAGIC;
        *protocol = PROTOCOL_10;
    }
    if (!ok) {
        LOG_INFO("Client %s refused: wrong protocol version", conn->address);
        conn_disconnect(conn, REASON_WRONG_PROTOCOL_VERSION, CONN_CLOSE_NOW);
    }
    return ok;
}

/* Makes room under the half-open cap, evicting the stalest handshake. Returns 0
 * if the connection had to be turned away instead. */
static int make_room_half_open(server_t* server, conn_t* conn)
{
    if (half_open_count(server) < half_open_cap(server)) {
        return 1;
    }
    player_t* victim = half_open_oldest(server);
    if (victim == NULL) {
        evt_log(NULL, "net", "action=refused why=half_open cap address=%s", conn->address);
        conn_disconnect(conn, REASON_SERVER_FULL, CONN_CLOSE_NOW);
        return 0;
    }
    evt_log(victim, "net", "action=drop why=half_open_oldest");
    proto10_evict(victim, "half-open cap");
    return 1;
}

void on_new_player_connection(server_t* server, conn_t* conn, uint32_t connect_data)
{
    /* nobody owns this connection yet, so a refusal cannot reach a player */
    conn_set_player(conn, CONN_NO_PLAYER);

    uint8_t protocol;
    if (!negotiate_protocol(conn, connect_data, &protocol)) {
        return;
    }
    if (player_banned(conn)) {
        conn_disconnect(conn, REASON_BANNED, CONN_CLOSE);
        return;
    }
    if (!make_room_half_open(server, conn)) {
        return;
    }

    uint8_t slot = take_free_id(server);
    if (slot == NO_FREE_ID) {
        conn_disconnect(conn, REASON_SERVER_FULL, CONN_CLOSE_NOW);
        LOG_WARNING("Server full. Kicking player");
        return;
    }

    player_t* p = ng_calloc(1, sizeof(player_t));
    init_player(server,
                p,
                0,
                0,
                (vector3f_t){0, 0, 0},
                (vector3f_t){1, 0, 0},
                (vector3f_t){0, 1, 0},
                (vector3f_t){0, 0, 1});
    p->id   = slot;
    p->conn = conn;
    conn_set_player(conn, slot);
    p->hp = 100;
    memcpy(p->ip.ip, conn->ip4, 4);
    snprintf(p->name, sizeof p->name, "%s", "Limbo");
    LOG_INFO("Player Limbo (%s, #%d) connected", conn->address, slot);

    p->timers.since_periodic_message = get_nanos();
    p->current_periodic_message      = server->periodic_messages;
    p->periodic_delay_index          = 0;
    p->protocol                      = protocol;
    p->state                         = protocol == PROTOCOL_10 ? STATE_PROTO10 : STATE_STARTING_MAP;

    HASH_ADD(hh, server->players, id, sizeof(uint8_t), p);
    HASH_SORT(server->players, player_sort);

    if (server->listen_mode && player_is_host(server, p)) {
        p->permissions |= 0x1F; /* all five roles, as the host */
        evt_log(p, "host", "action=admin permissions=%llu", (unsigned long long) p->permissions);
    }

    if (protocol != PROTOCOL_10) {
        legacy_on_connect(server, p, connect_data);
        return;
    }
    LOG_INFO("Player #%d speaks protocol 1.0", slot);
    proto10_begin(server, p);
}

/* ------------------------------------------------------------------ per-tick weapon bookkeeping */

#define MS_TO_NS(ms) ((ms) * 1000000ULL)

/* Rocket launcher and revolver reload their whole clip in one go. */
static void reload_whole_clip(player_t* player, uint64_t now)
{
    uint64_t duration = player->weapon == GAME_WEAPON_ROCKET ? ROCKET_RELOAD_MS : GAME_REVOLVER_RELOAD_MS;
    if (!diff_is_older_then(now, &player->timers.since_reload_start, MS_TO_NS(duration))) {
        return;
    }
    int refill = (int) player->default_clip - (int) player->weapon_clip;
    refill     = refill > player->weapon_reserve ? player->weapon_reserve : refill;
    refill     = refill < 0 ? 0 : refill;

    player->weapon_clip    = (uint8_t) (player->weapon_clip + refill);
    player->weapon_reserve = (uint8_t) (player->weapon_reserve - refill);
    player->reloading      = 0;
}

/* Rifle and SMG: a timed magazine swap. */
static void reload_magazine(server_t* server, player_t* player, uint64_t now)
{
    int      sniper   = weapon_is_sniper(player);
    uint64_t duration = sniper ? GAME_SNIPER_RELOAD_MS : 2500;
    if (!diff_is_older_then(now, &player->timers.since_reload_start, MS_TO_NS(duration))) {
        return;
    }
    int capacity = sniper ? GAME_SNIPER_CLIP : RIFLE_DEFAULT_CLIP;
    if (player->weapon == WEAPON_SMG) {
        capacity = SMG_DEFAULT_CLIP;
    }
    int missing  = capacity - player->weapon_clip;
    int leftover = player->weapon_reserve - missing;
    leftover     = leftover < 0 ? 0 : leftover;

    player->weapon_clip    = (uint8_t) (player->weapon_clip + (player->weapon_reserve - leftover));
    player->weapon_reserve = (uint8_t) leftover;
    player->reloading      = 0;
    if (profile_is_075()) {
        legacy_send_weapon_reload(server, player, 0);
    }
}

/* Shotgun: a single shell every half second. */
static void reload_one_shell(server_t* server, player_t* player, uint64_t now)
{
    if (!diff_is_older_then(now, &player->timers.since_reload_start, MS_TO_NS(500ULL))) {
        return;
    }
    int nothing_to_do = player->weapon_reserve == 0 || player->weapon_clip == SHOTGUN_DEFAULT_CLIP;
    if (nothing_to_do) {
        player->reloading = 0;
    } else {
        player->weapon_clip++;
        player->weapon_reserve--;
        if (player->weapon_clip == SHOTGUN_DEFAULT_CLIP) {
            player->reloading = 0;
        }
    }
    if (profile_is_075()) {
        legacy_send_weapon_reload(server, player, 0);
    }
}

static void reload_tick(server_t* server, player_t* player, uint64_t now)
{
    int kind = (int) player->weapon;
    if (kind == GAME_WEAPON_ROCKET || kind == GAME_WEAPON_REVOLVER) {
        reload_whole_clip(player, now);
    } else if (kind == WEAPON_RIFLE || kind == WEAPON_SMG) {
        reload_magazine(server, player, now);
    } else if (kind == WEAPON_SHOTGUN) {
        reload_one_shell(server, player, now);
    }
}

/* The delay the shot checks compare against: slightly below the official one,
 * and shortened further for a player who has recently been firing a bit fast. */
static uint64_t effective_shot_delay(player_t* player, uint64_t now)
{
    const uint64_t margin = 3000000ULL; /* 3 ms */

    player->timers.since_previous_shot = player->timers.since_last_shot;
    uint64_t since_shot = now - player->timers.since_last_shot;
    uint64_t official   = get_player_weapon_delay_nano(player);

    uint64_t surplus = 0;
    if (since_shot > official) {
        surplus = since_shot < 2 * official ? since_shot - official : official - (margin + 1);
    }
    return official - margin - surplus;
}

/* Trigger held: spend a round once the weapon delay has passed. */
static void firing_tick(server_t* server, player_t* player, uint64_t now)
{
    if (player->weapon_clip == 0) {
        return;
    }
    if (!diff_is_older_then(now, &player->timers.since_last_weapon_input, get_player_weapon_delay_nano(player))) {
        return;
    }
    player->weapon_clip--;
    if (player->weapon_clip != 0) {
        return;
    }
    player->primary_fire = 0;
    if (profile_is_075()) {
        legacy_send_weapon_input(server, player, 0);
    }
}

/* Scheduled server notices; the gap between them grows up to a ceiling. */
static void periodic_notice_tick(server_t* server, player_t* player, uint64_t now)
{
    if (server->periodic_delays == NULL) {
        return;
    }
    uint64_t gap = (uint64_t) server->periodic_delays[player->periodic_delay_index] * 60ULL * NANO_IN_SECOND;
    if (!diff_is_older_then(now, &player->timers.since_periodic_message, gap)) {
        return;
    }
    string_node_t* line;
    DL_FOREACH(server->periodic_messages, line)
    {
        send_server_notice(player, 0, line->string);
    }
    if (player->periodic_delay_index >= 4) {
        player->periodic_delay_index = 4;
    } else {
        player->periodic_delay_index++;
    }
}

static void weapon_tick(server_t* server, player_t* player)
{
    uint64_t now   = get_nanos();
    uint64_t delay = effective_shot_delay(player, now);

    if (diff_is_older_then_dont_update(now, player->timers.since_last_weapon_input, delay)) {
        set_default_player_pellets(player);
    }

    /* Comparing with literal 0 is inherited behaviour: a player who is not
     * mounted has mount_entity == P10_NO_OWNER, so this only fires for someone
     * seated on entity 0. It is left alone on purpose. */
    int trigger_down = player->mount_entity == 0 && player->primary_fire == 1 && player->reloading == 0 &&
                       player->item == TOOL_GUN && player->weapon != GAME_WEAPON_ROCKET;
    if (trigger_down) {
        firing_tick(server, player, now);
    } else if (player->primary_fire == 0 && player->reloading == 1 && player->item == TOOL_GUN) {
        reload_tick(server, player, now);
    }

    periodic_notice_tick(server, player, now);
}

static void mode_tick(server_t* server, player_t* player)
{
    gamemode_player_step(server, player);
    if (!diff_is_older_then(get_nanos(), &player->timers.since_last_intel_tent_check, NANO_IN_SECOND)) {
        return;
    }
    gamemode_player_tick(server, player);
    map_meta_player_tick(server, player); /* map rule common to all modes: boundary damage */
    plugins_on_player_tick(server, player);
}

void for_players(server_t* server)
{
    player_t *cur, *nxt;
    HASH_ITER(hh, server->players, cur, nxt)
    {
        lagcomp_record(server, cur);
        conduct_player_tick(server, cur);
        if (is_past_join_screen(cur)) {
            weapon_tick(server, cur);
        }
        if (cur->state == STATE_READY) {
            mode_tick(server, cur);
        }
    }
}
