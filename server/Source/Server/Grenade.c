/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

/* Explosions: thrown grenades each tick, the damage curves, and the blast helper
 * other explosives share. */

#include <Server/Grenade.h>

#include <Server/EventLog.h>
#include <Server/Gamemodes/Gamemode.h>
#include <Server/MapStore.h>
#include <Server/Nodes.h>
#include <Server/Packets/Packets.h>
#include <Server/Plugins.h>
#include <Server/Proto10/Entities.h>
#include <Server/Proto10/Objects.h>
#include <Server/Proto10/World.h>
#include <Server/Structs/ServerStruct.h>
#include <Util/Checks/PositionChecks.h>
#include <Util/Nanos.h>
#include <Util/Physics.h>
#include <math.h>
#include <stdlib.h>
#include <uthash/uthash.h>
#include <uthash/utlist.h>

/* terrain at or beyond this z (the water/bedrock layer) is never hurt or dug */
#define BLAST_FLOOR_Z 62
/* an explosion only hurts players inside this box on every axis */
#define BLAST_REACH 16.0f
#define KILL_REASON_GRENADE 3
#define BLAST_RESPAWN_SECS 5
#define NEIGHBOR_COUNT 54

/* Fills `out` with the 9 cells of one face patch: the plane sits `depth`
 * cells away along `axis`, spanning -1..1 on the other two axes. */
static int _face_patch(vector3i_t* out, vector3i_t centre, int axis, int depth)
{
    int filled = 0;
    for (int u = -1; u <= 1; u++) {
        for (int v = -1; v <= 1; v++) {
            int delta[3];
            delta[axis]           = depth;
            delta[(axis + 1) % 3] = u;
            delta[(axis + 2) % 3] = v;
            out[filled].x         = centre.x + delta[0];
            out[filled].y         = centre.y + delta[1];
            out[filled].z         = centre.z + delta[2];
            filled++;
        }
    }
    return filled;
}

vector3i_t* getGrenadeNeighbors(vector3i_t pos)
{
    static vector3i_t cells[NEIGHBOR_COUNT];
    static const int  depths[2] = {-2, 2};
    int               used      = 0;

    for (int axis = 0; axis < 3; axis++) {
        for (int k = 0; k < 2; k++) {
            used += _face_patch(cells + used, pos, axis, depths[k]);
        }
    }
    return cells;
}

/* True when the player is within the blast box around `at`; the absolute
 * offsets are written to `off`. */
static int _in_blast_box(const player_t* p, vector3f_t at, float off[3])
{
    off[0] = fabsf(p->movement.position.x - at.x);
    off[1] = fabsf(p->movement.position.y - at.y);
    off[2] = fabsf(p->movement.position.z - at.z);
    return off[0] < BLAST_REACH && off[1] < BLAST_REACH && off[2] < BLAST_REACH;
}

uint8_t explosion_damage_at(server_t* server, player_t* damaged_player, vector3f_t at)
{
    float off[3];
    if (!_in_blast_box(damaged_player, at, off)) {
        return 0;
    }
    if (at.z >= BLAST_FLOOR_Z) {
        return 0;
    }
    const vector3f_t* body = &damaged_player->movement.position;
    if (!physics_can_see(server, body->x, body->y, body->z, at.x, at.y, at.z)) {
        return 0;
    }

    float dist_sq = off[0] * off[0] + off[1] * off[1] + off[2] * off[2];
    if (dist_sq == 0.0f) {
        return 100;
    }
    float raw = 4096.0f / dist_sq;
    if (raw > 100.0f) {
        return 100;
    }
    return (uint8_t) raw;
}

uint8_t get_grenade_damage(server_t* server, player_t* damaged_player, grenade_t* grenade)
{
    return explosion_damage_at(server, damaged_player, grenade->position);
}

/* Fraction of the body (weights 0.5 / 0.3 / 0.2 for three sample heights) that
 * a ray from the blast centre can reach without hitting terrain. */
static float _exposed_share(server_t* server, const player_t* victim, vector3f_t at)
{
    static const float tall_samples[3]   = {0.0f, 0.9f, 1.8f};
    static const float ducked_samples[3] = {0.0f, 0.45f, 0.9f};
    static const float share[3]          = {0.5f, 0.3f, 0.2f};
    const float*       sample_z          = victim->crouching ? ducked_samples : tall_samples;

    float total = 0.0f;
    for (int k = 0; k < 3; k++) {
        float ox  = victim->movement.position.x - at.x;
        float oy  = victim->movement.position.y - at.y;
        float oz  = victim->movement.position.z + sample_z[k] - at.z;
        float len = sqrtf(ox * ox + oy * oy + oz * oz);
        if (len < 1e-6f) {
            total += share[k];
            continue;
        }
        long hit_x, hit_y, hit_z;
        int  blocked = physics_cast_ray(server, at.x + ox * 0.1f, at.y + oy * 0.1f, at.z + oz * 0.1f, ox / len,
                                        oy / len, oz / len, len, &hit_x, &hit_y, &hit_z);
        if (!blocked) {
            total += share[k];
        }
    }
    return total;
}

/* Battle-style damage: quadratic falloff towards `radius`, multiplied by how
 * much of the body is out in the open. */
static long retail_damage(server_t* server, player_t* victim, vector3f_t at, float peak, float radius)
{
    float mid_z = victim->movement.position.z + (victim->crouching ? 1.25f : 0.75f);
    float gx    = victim->movement.position.x - at.x;
    float gy    = victim->movement.position.y - at.y;
    float gz    = mid_z - at.z;
    float d2    = gx * gx + gy * gy + gz * gz;
    float r2    = radius * radius;

    if (at.z >= BLAST_FLOOR_Z || d2 >= r2) {
        return 0;
    }

    float open = _exposed_share(server, victim, at);
    if (open > 0.0f) {
        return (long) (peak * (r2 - d2) / r2 * open + 0.5f);
    }
    return 0;
}

/* Damage every living player in play; returns how many were hurt. */
static int _blast_players(server_t* server, player_t* attacker, vector3f_t pos, float damage_scale, float self_scale,
                          uint8_t kill_reason, float peak, float radius)
{
    int       hurt = 0;
    player_t *target, *iter_next;
    HASH_ITER(hh, server->players, target, iter_next)
    {
        if (!target->alive || target->state != STATE_READY) {
            continue;
        }
        float scale = (target == attacker) ? self_scale : damage_scale;
        float base;
        if (radius > 0.0f) {
            base = (float) retail_damage(server, target, pos, peak, radius);
        } else {
            base = (float) explosion_damage_at(server, target, pos);
        }
        long value = (long) (base * scale + 0.5f);
        if (value <= 0) {
            continue;
        }
        send_set_hp(server, attacker, target, value, 1, kill_reason, BLAST_RESPAWN_SECS, 1, pos);
        hurt++;
    }
    return hurt;
}

/* Removes every solid, editable cell inside the cube of half-size `half`
 * around (cx,cy,cz). Returns how many cells were removed. */
static int _carve_cube(server_t* server, map_store_t* map, int cx, int cy, int cz, int half)
{
    int removed = 0;
    for (int x = cx - half; x <= cx + half; x++) {
        for (int y = cy - half; y <= cy + half; y++) {
            for (int z = cz - half; z <= cz + half; z++) {
                int diggable = z >= 0 && z < BLAST_FLOOR_Z && map_inside(map, x, y, z) && map_solid(map, x, y, z)
                            && gamemode_cell_editable(server, x, y, z);
                if (!diggable) {
                    continue;
                }
                map_set_air(map, x, y, z);
                proto10_world_cell(server, x, y, z, P10_WORLD_CAUSE_PLAYER);
                removed++;
            }
        }
    }
    return removed;
}

/* After digging, test the cells on the outer skin of the cube for pieces that
 * lost their support. */
static void _check_skin(server_t* server, map_store_t* map, int cx, int cy, int cz, int half)
{
    for (int x = cx - half; x <= cx + half; x++) {
        for (int y = cy - half; y <= cy + half; y++) {
            for (int z = cz - half; z <= cz + half; z++) {
                int interior = abs(x - cx) < half && abs(y - cy) < half && abs(z - cz) < half;
                if (interior || z < 0 || z >= BLAST_FLOOR_Z || !map_inside(map, x, y, z)) {
                    continue;
                }
                check_node(server, (vector3i_t){x, y, z});
            }
        }
    }
}

static int blast(server_t*   server,
                 player_t*   attacker,
                 vector3f_t  pos,
                 int         crater,
                 float       damage_scale,
                 float       self_scale,
                 uint8_t     kill_reason,
                 const char* cause,
                 float       peak,
                 float       radius)
{
    plugins_on_explode(server, attacker, pos.x, pos.y, pos.z);

    int hurt = _blast_players(server, attacker, pos, damage_scale, self_scale, kill_reason, peak, radius);

    map_store_t* map     = &server->s_map.map;
    int          cleared = 0;
    int          bx      = (int) floorf(pos.x);
    int          by      = (int) floorf(pos.y);
    int          bz      = (int) floorf(pos.z);

    if (crater > 0 && plugins_on_destroy(server, attacker, bx, by, bz, cause)) {
        cleared = _carve_cube(server, map, bx, by, bz, crater);
        if (cleared > 0) {
            _check_skin(server, map, bx, by, bz, crater + 1);
        }
    }

    proto10_objects_grenade(server, attacker, pos);
    if (cleared > 0) {
        gamemode_terrain_changed(server, 0);
    }
    evt_log(attacker, "explosion", "cause=%s at=%.1f,%.1f,%.1f crater=%d cleared=%d hurt=%d",
            cause != NULL ? cause : "", pos.x, pos.y, pos.z, crater, cleared, hurt);
    return cleared;
}

int explosion_blast(server_t*   server,
                    player_t*   attacker,
                    vector3f_t  pos,
                    int         crater,
                    float       damage_scale,
                    float       self_scale,
                    uint8_t     kill_reason,
                    const char* cause)
{
    return blast(server, attacker, pos, crater, damage_scale, self_scale, kill_reason, cause, 0.0f, 0.0f);
}

int explosion_blast_retail(server_t*   server,
                           player_t*   attacker,
                           vector3f_t  pos,
                           int         crater,
                           float       peak,
                           float       radius,
                           float       self_scale,
                           uint8_t     kill_reason,
                           const char* cause)
{
    return blast(server, attacker, pos, crater, 1.0f, self_scale, kill_reason, cause, peak, radius);
}

static void _drop_grenade(server_t* server, player_t* owner, grenade_t* g)
{
    proto10_entities_grenade_removed(server, owner, g);
    DL_DELETE(owner->grenade, g);
    free(g);
}

void grenades_clear_all(server_t* server)
{
    player_t *owner, *owner_next;
    HASH_ITER(hh, server->players, owner, owner_next)
    {
        grenade_t *g, *g_next;
        DL_FOREACH_SAFE(owner->grenade, g, g_next)
        {
            _drop_grenade(server, owner, g);
        }
    }
}

static void log_grenade_hit(server_t* server, player_t* thrower, player_t* victim, vector3f_t at, int damage)
{
    float off[3] = {victim->movement.position.x - at.x, victim->movement.position.y - at.y,
                    victim->movement.position.z - at.z};
    if (fabsf(off[0]) >= BLAST_REACH || fabsf(off[1]) >= BLAST_REACH || fabsf(off[2]) >= BLAST_REACH) {
        return;
    }
    const vector3f_t* body = &victim->movement.position;
    int               sight = 0;
    if (physics_can_see(server, body->x, body->y, body->z, at.x, at.y, at.z)) {
        sight = 1;
    }
    evt_log(thrower, "grenade_blast", "victim=%s at=%.1f,%.1f,%.1f dist=%.1f sight=%d damage=%d", victim->name, at.x,
            at.y, at.z, sqrtf(off[0] * off[0] + off[1] * off[1] + off[2] * off[2]), sight, damage);
}

/* Replaces the 3x3 column of cells (in x,y) at height z around the blast. */
static void _dig_layer(server_t* server, map_store_t* map, vector3f_t pos, int z)
{
    int west  = (int) floorf(pos.x - 1);
    int north = (int) floorf(pos.y - 1);
    for (int x = west; x < west + 3; x++) {
        for (int y = north; y < north + 3; y++) {
            if (valid_pos_3f(server, (float) x, (float) y, (float) z)) {
                map_set_air(map, x, y, z);
                proto10_world_cell(server, x, y, z, P10_WORLD_CAUSE_PLAYER);
            }
        }
    }
}

/* Digs the 3x3x3 cube round the grenade (when allowed) and then checks the
   surroundings for structures left floating. */
static void grenade_terrain(server_t* server, vector3f_t pos, int may_dig)
{
    map_store_t* map = &server->s_map.map;
    int          col_x = (int) pos.x;
    int          col_y = (int) pos.y;
    int          z_hi  = (int) (pos.z + 1);

    for (int z = (int) (pos.z - 1); z <= z_hi; z++) {
        if (z >= BLAST_FLOOR_Z) {
            continue;
        }
        if (may_dig && z >= 0 && z < map->size_z) {
            _dig_layer(server, map, pos, z);
        }
        vector3i_t* ring = getGrenadeNeighbors((vector3i_t){col_x, col_y, z});
        for (int i = 0; i < NEIGHBOR_COUNT; i++) {
            if (valid_pos_v3i(server, ring[i])) {
                check_node(server, ring[i]);
            }
        }
    }
}

static void explode_grenade(server_t* server, player_t* player, grenade_t* g)
{
    int may_dig = 0;
    if (!(gamemode_player_rules(server, player) & GM_RULE_NO_DESTROY) &&
        gamemode_grenade_can_destroy(server, g->position)) {
        may_dig = plugins_on_destroy(server, player, (int) g->position.x, (int) g->position.y, (int) g->position.z,
                                     "grenade");
    }
    plugins_on_explode(server, player, g->position.x, g->position.y, g->position.z);

    player_t *victim, *victim_next;
    HASH_ITER(hh, server->players, victim, victim_next)
    {
        if (victim->state != STATE_READY) {
            continue;
        }
        uint8_t dmg = get_grenade_damage(server, victim, g);
        log_grenade_hit(server, player, victim, g->position, dmg);
        if (dmg > 0) {
            send_set_hp(server, player, victim, dmg, 1, KILL_REASON_GRENADE, BLAST_RESPAWN_SECS, 1, g->position);
        }
    }

    grenade_terrain(server, g->position, may_dig);

    proto10_objects_grenade(server, player, g->position);
    proto10_entities_grenade_exploded(server, player, g);
    g->sent = 0;
    DL_DELETE(player->grenade, g);
    free(g);
    gamemode_terrain_changed(server, 0);
}

void handle_grenade(server_t* server, player_t* player)
{
    if (player->state == STATE_DISCONNECTED) {
        grenade_t* probe;
        int        pending = 0;
        DL_COUNT(player->grenade, probe, pending);
        if (pending == 0) {
            HASH_DELETE(hh, server->players, player);
            free(player);
            return;
        }
    }

    grenade_t *g, *following;
    DL_FOREACH_SAFE(player->grenade, g, following)
    {
        if (g->sent) {
            physics_move_grenade(server, g, &server->physics);
            double elapsed = (double) (get_nanos() - g->time_since_sent) / 1e9;
            if (elapsed >= (double) g->fuse) {
                explode_grenade(server, player, g);
            }
        }
    }
}
