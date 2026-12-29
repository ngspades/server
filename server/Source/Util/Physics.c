/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

/* World physics of the 0.75 game: sight rays, hit cones, player movement and
 * grenade flight. Clients run the same arithmetic, so everything is single
 * precision, evaluated in the stated order, with truncating conversions. */

/* Keep the compiler from fusing multiply-adds: results must match the client.
   GCC does not know the pragma: CMakeLists.txt gives it -ffp-contract=off. */
#ifdef __clang__
#pragma STDC FP_CONTRACT OFF
#endif

#include <Server/Classes.h>
#include <Server/Gamemodes/Gamemode.h>
#include <Server/Profile.h>
#include <Util/Enums.h>
#include <Util/Nanos.h>
#include <Util/Physics.h>
#include <devices/devices.h>
#include <flight/flight.h>
#include <math.h>
#include <stdlib.h>
#include <modes/modes.h>
#include <physics/box.h>
#include <physics/solid.h>
#include <uthash/uthash.h>

#define DIAGONAL_FACTOR 0.70710678f
#define FALL_SLOW_DOWN  0.24f

float physics_jump_velocity        = PHYSICS_JUMP_VELOCITY;
float physics_fall_damage_velocity = PHYSICS_FALL_DAMAGE_VELOCITY;

/* ---------------------------------------------------------------- vectors */

/* Right-hand and up-on-screen vectors for a look direction. */
static void side_vectors(vector3f_t look, float len, vector3f_t* strafe, vector3f_t* height)
{
    strafe->x = -look.y / len;
    strafe->y = look.x / len;
    strafe->z = 0.0f;
    height->x = -look.z * strafe->y;
    height->y = look.z * strafe->x;
    height->z = look.x * strafe->y - look.y * strafe->x;
}

float physics_distance_3d(float x1, float y1, float z1, float x2, float y2, float z2)
{
    double sum = pow(x2 - x1, 2) + pow(y2 - y1, 2) + pow(z2 - z1, 2);
    return sqrtf((float) sum);
}

int physics_validate_hit(vector3f_t shooter, vector3f_t orientation, vector3f_t otherPos, float tolerance)
{
    vector3f_t strafe, height;
    float len = sqrtf(orientation.x * orientation.x + orientation.y * orientation.y);
    side_vectors(orientation, len, &strafe, &height);

    float rx = otherPos.x - shooter.x;
    float ry = otherPos.y - shooter.y;
    float rz = otherPos.z - shooter.z;

    float cz = rx * orientation.x + ry * orientation.y + rz * orientation.z;
    float r  = 1.0f / cz;
    float cx = rx * strafe.x + ry * strafe.y + rz * strafe.z;
    float x  = cx * r;
    float cy = rx * height.x + ry * height.y + rz * height.z;
    float y  = cy * r;
    r        = r * tolerance;

    return (x - r < 0) && (x + r > 0) && (y - r < 0) && (y + r > 0);
}

void physics_reorient_player(player_t* player, vector3f_t* orientation)
{
    player->movement.forward_orientation = *orientation;
    float len = sqrtf(orientation->x * orientation->x + orientation->y * orientation->y);
    if (len == 0.0f) {
        return;
    }
    side_vectors(*orientation, len, &player->movement.strafe_orientation, &player->movement.height_orientation);
}

/* ------------------------------------------------------------- ray walks */

typedef struct {
    long cell[3];  /* current cell */
    long goal[3];  /* last cell */
    long dir[3];   /* step direction per axis */
    long acc[3];   /* error accumulators */
    long inc[3];   /* accumulator increments */
    long steps;    /* number of cells between start and goal */
} ray_walk_t;

static void ray_walk_init(ray_walk_t* w, float x0, float y0, float z0, float x1, float y1, float z1)
{
    const float from[3] = {x0, y0, z0};
    const float to[3]   = {x1, y1, z1};
    float first[3];
    float span[3];

    w->steps = 0;
    for (int k = 0; k < 3; ++k) {
        w->cell[k] = (long) (from[k] - 0.5f);
        w->goal[k] = (long) (to[k] - 0.5f);
        w->dir[k]  = 0;
        first[k]   = 0.0f;
        span[k]    = 0.0f;

        if (w->goal[k] < w->cell[k]) {
            w->dir[k] = -1;
            first[k]  = from[k] - (float) w->cell[k];
            span[k]   = (from[k] - to[k]) * 1024;
            w->steps += w->cell[k] - w->goal[k];
        } else if (w->goal[k] != w->cell[k]) {
            w->dir[k] = 1;
            first[k]  = (float) (w->cell[k] + 1) - from[k];
            span[k]   = (to[k] - from[k]) * 1024;
            w->steps += w->goal[k] - w->cell[k];
        }
    }

    w->acc[0] = (long) (first[0] * span[2] - first[2] * span[0]);
    w->inc[0] = (long) span[0];
    w->acc[1] = (long) (first[1] * span[2] - first[2] * span[1]);
    w->inc[1] = (long) span[1];
    w->acc[2] = (long) (first[1] * span[0] - first[0] * span[1]);
    w->inc[2] = (long) span[2];
}

static void ray_walk_step(ray_walk_t* w)
{
    if (((w->acc[0] | w->acc[1]) >= 0) && w->cell[2] != w->goal[2]) {
        w->cell[2] += w->dir[2];
        w->acc[0] -= w->inc[0];
        w->acc[1] -= w->inc[1];
    } else if (w->acc[2] >= 0 && w->cell[0] != w->goal[0]) {
        w->cell[0] += w->dir[0];
        w->acc[0] += w->inc[2];
        w->acc[2] -= w->inc[1];
    } else {
        w->cell[1] += w->dir[1];
        w->acc[1] += w->inc[2];
        w->acc[2] += w->inc[0];
    }
}

/* Solid test for sight rays: the map repeats sideways, nothing above the
 * world, everything below it. */
static int sight_solid(server_t* server, long x, long y, long z)
{
    map_store_t* m = &server->s_map.map;
    if (z < 0) {
        return 0;
    }
    if (z >= m->size_z) {
        return 1;
    }
    return map_solid(m, (int) (x & (m->size_x - 1)), (int) (y & (m->size_y - 1)), (int) z);
}

long physics_can_see(server_t* server, float x0, float y0, float z0, float x1, float y1, float z1)
{
    ray_walk_t w;
    ray_walk_init(&w, x0, y0, z0, x1, y1, z1);
    if (w.steps > 32) {
        w.steps = 32;
    }
    for (long n = w.steps; n > 0; --n) {
        ray_walk_step(&w);
        if (sight_solid(server, w.cell[0], w.cell[1], w.cell[2])) {
            return 0;
        }
    }
    return 1;
}

long physics_cast_ray(server_t* server, float x0, float y0, float z0, float x1, float y1, float z1, float length,
    long* x, long* y, long* z)
{
    ray_walk_t w;
    ray_walk_init(&w, x0, y0, z0, x0 + x1 * length, y0 + y1 * length, z0 + z1 * length);
    if ((float) w.steps > length) {
        w.steps = (long) length;
    }
    for (long n = w.steps; n > 0; --n) {
        ray_walk_step(&w);
        if (sight_solid(server, w.cell[0], w.cell[1], w.cell[2])) {
            *x = w.cell[0];
            *y = w.cell[1];
            *z = w.cell[2];
            return 1;
        }
    }
    return 0;
}

/* Solid test for the strict segment check: outside the map and the water
 * row count as free. */
static int segment_solid(server_t* server, int x, int y, int z)
{
    map_store_t* m = &server->s_map.map;
    if (x < 0 || y < 0 || z < 0 || x >= m->size_x || y >= m->size_y || z >= m->size_z - 1) {
        return 0;
    }
    return map_solid(m, x, y, z);
}

uint8_t physics_line_clear(server_t* server, float x0, float y0, float z0, float x1, float y1, float z1)
{
    const float from[3] = {x0, y0, z0};
    const float to[3]   = {x1, y1, z1};
    int cell[3], last[3], step[3];
    float next[3], unit[3];
    int total = 0;

    for (int k = 0; k < 3; ++k) {
        cell[k]  = (int) floorf(from[k]);
        last[k]  = (int) floorf(to[k]);
        float dv = to[k] - from[k];
        step[k]  = dv > 0 ? 1 : -1;
        if (dv != 0) {
            float edge = (dv > 0) ? (float) (cell[k] + 1) - from[k] : from[k] - (float) cell[k];
            next[k]    = edge / fabsf(dv);
            unit[k]    = 1.0f / fabsf(dv);
        } else {
            next[k] = unit[k] = 2.0f;
        }
        total += abs(last[k] - cell[k]);
    }

    for (int n = 0; n < total && n < 2048; ++n) {
        int axis;
        if (next[0] <= next[1] && next[0] <= next[2]) {
            axis = 0;
        } else if (next[1] <= next[2]) {
            axis = 1;
        } else {
            axis = 2;
        }
        cell[axis] += step[axis];
        next[axis] += unit[axis];
        if (segment_solid(server, cell[0], cell[1], cell[2])) {
            return 0;
        }
    }
    return 1;
}

/* ------------------------------------------------------- player movement */

/* Solid test for the player's body box. */
static int body_blocked(server_t* server, float x, float y, float z)
{
    map_store_t* m = &server->s_map.map;
    if (x < 0 || x >= m->size_x || y < 0 || y >= m->size_y) {
        return 1;
    }
    if (z < 0) {
        return 0;
    }
    int sz = (int) z;
    if (sz == m->size_z - 1) {
        sz = m->size_z - 2;
    } else if (sz >= m->size_z) {
        return 1;
    }
    return map_solid(m, (int) x, (int) y, sz);
}

static int corners_blocked(server_t* server, float xa, float xb, float ya, float yb, float z)
{
    return body_blocked(server, xa, ya, z) | body_blocked(server, xa, yb, z) | body_blocked(server, xb, ya, z)
        | body_blocked(server, xb, yb, z);
}

int physics_try_uncrouch(server_t* server, player_t* player)
{
    const float hw = GAME_BOX_HALF_WIDTH;
    vector3f_t* pos = &player->movement.position;
    float xa = pos->x - hw, xb = pos->x + hw;
    float ya = pos->y - hw, yb = pos->y + hw;
    float low  = pos->z + 2.25f;
    float high = pos->z - 1.35f;

    if (player->airborne && !corners_blocked(server, xa, xb, ya, yb, low)) {
        return 1;
    }
    if (!corners_blocked(server, xa, xb, ya, yb, high)) {
        pos->z -= 0.9f;
        player->movement.eye_pos.z -= 0.9f;
        return 1;
    }
    return 0;
}

/* Is the leading face of the box free at height `z` above the lift? `along_x`
 * selects which horizontal axis is being moved. */
static int face_clear(server_t* server, int along_x, float lead, float lo, float hi, float z)
{
    if (along_x) {
        return !body_blocked(server, lead, lo, z) && !body_blocked(server, lead, hi, z);
    }
    return !body_blocked(server, lo, lead, z) && !body_blocked(server, hi, lead, z);
}

/* Moves one horizontal axis to `nc`, climbing a one block step when allowed.
 * Returns 1 when the body climbed. */
static int move_axis(server_t* server, int along_x, float nc, float lo, float hi, float lift, float span,
    int can_climb, float* position, float* velocity, int block_zeroes)
{
    float lead = nc + ((*velocity < 0) ? -GAME_BOX_HALF_WIDTH : GAME_BOX_HALF_WIDTH);
    float z    = span;

    while (z >= GAME_BOX_SCAN_END && face_clear(server, along_x, lead, lo, hi, lift + z)) {
        z -= GAME_BOX_SCAN_STEP;
    }
    if (z < GAME_BOX_SCAN_END) {
        *position = nc;
        return 0;
    }

    if (can_climb) {
        z = GAME_BOX_CLIMB_START;
        while (z >= GAME_BOX_CLIMB_END && face_clear(server, along_x, lead, lo, hi, lift + z)) {
            z -= GAME_BOX_SCAN_STEP;
        }
        if (z < GAME_BOX_CLIMB_END) {
            *position = nc;
            return 1;
        }
        *velocity = 0;
        return 0;
    }

    if (block_zeroes) {
        *velocity = 0;
    }
    return 0;
}

/* Players cannot pass through each other in modes that ask for it (1.0 only). */
static void clip_against_players(server_t* server, player_t* player, float ox, float oy, float offset, float span)
{
    if (profile_is_075() || !(gamemode_player_rules(server, player) & GM_RULE_SOLID_PLAYERS)) {
        return;
    }

    vector3f_t* pos = &player->movement.position;
    float nx = pos->x, ny = pos->y;
    int changed = 0;
    player_t *other, *tmp;

    HASH_ITER(hh, server->players, other, tmp)
    {
        if (other == player || !other->alive || other->state != STATE_READY
            || (other->team != TEAM_A && other->team != TEAM_B)) {
            continue;
        }
        if (!game_solid_height(pos->z, other->movement.position.z)) {
            continue;
        }
        changed |= game_solid_clip(ox, oy, &nx, &ny, other->movement.position.x, other->movement.position.y,
            GAME_SOLID_DIST, GAME_SOLID_NUDGE, (player->id < other->id) ? 1.0f : -1.0f);
    }
    if (!changed) {
        return;
    }

    for (float z = span; z >= GAME_BOX_SCAN_END; z -= GAME_BOX_SCAN_STEP) {
        if (corners_blocked(server, nx - GAME_BOX_HALF_WIDTH, nx + GAME_BOX_HALF_WIDTH, ny - GAME_BOX_HALF_WIDTH,
                ny + GAME_BOX_HALF_WIDTH, pos->z + offset + z)) {
            nx = ox;
            ny = oy;
            break;
        }
    }
    pos->x = nx;
    pos->y = ny;
}

void physics_box_clip_move(server_t* server, player_t* player, physics_t* physics)
{
    const float hw  = GAME_BOX_HALF_WIDTH;
    vector3f_t* pos = &player->movement.position;
    vector3f_t* vel = &player->movement.velocity;

    float ox   = pos->x;
    float oy   = pos->y;
    float step = physics->fsynctics * 32.0f;
    float nx   = step * vel->x + pos->x;
    float ny   = step * vel->y + pos->y;

    float offset, span;
    if (player->crouching) {
        offset = GAME_BOX_LIFT_CROUCH;
        span   = GAME_BOX_SPAN_CROUCH;
    } else {
        offset = GAME_BOX_LIFT_STAND;
        span   = GAME_BOX_SPAN_STAND;
    }
    float nz = pos->z + offset;

    int sprint_ok  = player->protocol == PROTOCOL_10 && game_device_sprint_climbs(player->device_input);
    int can_climb  = !player->crouching && player->movement.forward_orientation.z < 0.5f
        && (!player->sprinting || sprint_ok);

    int climbed = move_axis(server, 1, nx, pos->y - hw, pos->y + hw, nz, span, can_climb, &pos->x, &vel->x, 1);
    climbed |= move_axis(server, 0, ny, pos->x - hw, pos->x + hw, nz, span, can_climb && !climbed, &pos->y,
        &vel->y, !climbed);

    if (climbed) {
        vel->x *= 0.5f;
        vel->y *= 0.5f;
        player->lastclimb = physics->ftotclk;
        nz -= 1.0f;
        span = GAME_BOX_CLIMB_LAND;
    } else {
        if (vel->z < 0) {
            span = -span;
        }
        nz += vel->z * physics->fsynctics * 32.f;
    }

    player->airborne = 1;
    player->wade     = pos->z > GAME_WADE_Z_OF(server->s_map.map.size_z);

    if (corners_blocked(server, pos->x - hw, pos->x + hw, pos->y - hw, pos->y + hw, nz + span)) {
        if (vel->z >= 0) {
            player->airborne = 0;
        }
        vel->z = 0;
    } else {
        pos->z = nz - offset;
    }

    clip_against_players(server, player, ox, oy, offset, (player->crouching) ? GAME_BOX_SPAN_CROUCH : GAME_BOX_SPAN_STAND);

    player->movement.eye_pos = *pos;
    float since_climb        = player->lastclimb - physics->ftotclk;
    if (since_climb > -0.25f) {
        player->movement.eye_pos.z += (since_climb + 0.25f) / 0.25f;
    }
}

static float walk_scale(server_t* server, player_t* player, float fsynctics)
{
    float f = fsynctics;

    if (player->airborne) {
        if (player->jetpack_thrusting) {
            f *= server->jetpack.air_control;
        } else if (player->jetpack_equipped && player->jetpack_fuel > 0) {
            f *= server->jetpack.glide_control;
        } else {
            f *= 0.1f;
        }
    } else if (player->crouching) {
        f *= 0.3f;
    } else if (player->secondary_fire && player->item == TOOL_GUN) {
        f *= 0.5f;
    } else if (player->sneaking) {
        f *= 0.5f;
    } else if (player->sprinting) {
        f *= (player->class_sprint > 0) ? player->class_sprint : 1.3f;
    }

    if (player->fast && !player->airborne) {
        f *= player->slowed ? GAME_ZOMBIE_SLOWED : GAME_ZOMBIE_SPEED;
    }
    if (player->class_speed > 0 && !player->airborne && !(player->sprinting && player->class_sprint > 0)) {
        f *= player->class_speed;
    }
    if (player->move_scale > 0 && player->move_scale < 1 && !player->airborne) {
        f *= player->move_scale;
    }
    return f;
}

static void apply_jump(player_t* player)
{
    vector3f_t* vel = &player->movement.velocity;
    player->jumping = 0;

    if (player->high_jump && player->leap_charge != 0) {
        float c = game_zombie_leap_charge(player->leap_charge);
        vel->z  = game_zombie_leap_up(c);
        float fx = player->movement.forward_orientation.x;
        float fy = player->movement.forward_orientation.y;
        float L  = sqrtf(fx * fx + fy * fy);
        if (L > 0.001f) {
            vel->x += fx / L * game_zombie_leap_forward(c);
            vel->y += fy / L * game_zombie_leap_forward(c);
        }
    } else {
        vel->z = (player->jump_velocity < 0.0f) ? player->jump_velocity : -physics_jump_velocity;
    }
    player->leap_charge = 0;
}

static void apply_jetpack(server_t* server, player_t* player, physics_t* physics)
{
    int was = player->jetpack_thrusting;
    float since_damage;
    if (player->hurt_at == 0) {
        since_damage = 1.0e9f;
    } else {
        int64_t age = (int64_t) (get_nanos() - player->hurt_at);
        if (age < 0) {
            age = 0;
        }
        since_damage = (float) ((double) age / 1e9);
    }
    int thrust = 0;
    if (player->jetpack_equipped) {
        thrust = flight_step(&server->jetpack, &player->jetpack_fuel, player->jetpack_input, player->airborne,
            player->movement.position.z, &player->movement.velocity.z, physics->fsynctics, since_damage, !was);
    }
    player->jetpack_thrusting = thrust ? 1 : 0;
}

static void free_flight(server_t* server, player_t* player, physics_t* physics)
{
    const vector3f_t* fo = &player->movement.forward_orientation;
    const vector3f_t* so = &player->movement.strafe_orientation;
    float look[3] = {fo->x, fo->y, fo->z};
    float side[2] = {so->x, so->y};
    float v[3];

    float l3 = sqrtf(look[0] * look[0] + look[1] * look[1] + look[2] * look[2]);
    if (l3 > 0.001f) {
        look[0] /= l3;
        look[1] /= l3;
        look[2] /= l3;
    }
    float l2 = sqrtf(side[0] * side[0] + side[1] * side[1]);
    if (l2 > 0.001f) {
        side[0] /= l2;
        side[1] /= l2;
    }

    flight_free(look, side, player->move_forward, player->move_backwards, player->move_left, player->move_right,
        player->fly_up, player->crouching, player->sprinting, v);

    player->jumping           = 0;
    player->movement.velocity = (vector3f_t) {v[0], v[1], v[2]};
    physics_box_clip_move(server, player, physics);
}

long physics_move_player(server_t* server, player_t* player, physics_t* physics)
{
    vector3f_t* vel = &player->movement.velocity;
    vector3f_t* pos = &player->movement.position;
    float dt        = physics->fsynctics;

    if (player->flying) {
        free_flight(server, player, physics);
        return 0;
    }

    if (player->jumping) {
        apply_jump(player);
    }
    apply_jetpack(server, player, physics);

    float f = walk_scale(server, player, dt);
    if ((player->move_forward || player->move_backwards) && (player->move_left || player->move_right)) {
        f *= DIAGONAL_FACTOR;
    }

    const vector3f_t* fwd  = &player->movement.forward_orientation;
    const vector3f_t* side = &player->movement.strafe_orientation;
    if (player->move_forward) {
        vel->x += fwd->x * f;
        vel->y += fwd->y * f;
    } else if (player->move_backwards) {
        vel->x -= fwd->x * f;
        vel->y -= fwd->y * f;
    }
    if (player->move_left) {
        vel->x -= side->x * f;
        vel->y -= side->y * f;
    } else if (player->move_right) {
        vel->x += side->x * f;
        vel->y += side->y * f;
    }

    /* Gravity, then friction. */
    f = dt + 1;
    vel->z += dt;
    vel->z /= f;
    if (player->wade) {
        f = dt * (player->class_water > 0 ? player->class_water : 6.0f) + 1;
    } else if (!player->airborne) {
        f = dt * 4.0f + 1;
    }
    vel->x /= f;
    vel->y /= f;

    float impact = vel->z;
    float z_start = pos->z;
    physics_box_clip_move(server, player, physics);

    float dz = pos->z - z_start;
    if (dz > 0) {
        player->fall_dist += dz;
    } else if (dz < -0.1f) {
        player->fall_dist = 0;
    }

    if (vel->z != 0) {
        return 0;
    }

    long class_fall = classes_fall_damage(server, player);
    if (class_fall >= 0) {
        if (impact > FALL_SLOW_DOWN) {
            vel->x *= 0.5f;
            vel->y *= 0.5f;
            return class_fall > 0 ? class_fall : -1;
        }
        return class_fall;
    }
    if (impact > FALL_SLOW_DOWN) {
        vel->x *= 0.5f;
        vel->y *= 0.5f;
        if (impact > physics_fall_damage_velocity) {
            impact -= physics_fall_damage_velocity;
            return (long) (impact * impact * PHYSICS_FALL_DAMAGE_SCALAR);
        }
        return -1;
    }
    return 0;
}

/* ---------------------------------------------------------------- grenades */

/* Solid test for grenades: they fly off the sides, and the water row reads
 * as the row above it. */
static int grenade_solid(server_t* server, long x, long y, long z)
{
    map_store_t* m = &server->s_map.map;
    if (x < 0 || x >= m->size_x || y < 0 || y >= m->size_y || z < 0) {
        return 0;
    }
    int sz = (int) z;
    if (sz == m->size_z - 1) {
        sz = m->size_z - 2;
    } else if (sz >= m->size_z - 1) {
        return 1;
    }
    return map_solid(m, (int) x, (int) y, sz);
}

int physics_move_grenade(server_t* server, grenade_t* grenade, physics_t* physics)
{
    vector3f_t* pos = &grenade->position;
    vector3f_t* vel = &grenade->velocity;
    vector3f_t before = *pos;

    float f = physics->fsynctics * 32;
    vel->z += physics->fsynctics;
    pos->x += vel->x * f;
    pos->y += vel->y * f;
    pos->z += vel->z * f;

    long nx = (long) floorf(pos->x);
    long ny = (long) floorf(pos->y);
    long nz = (long) floorf(pos->z);
    if (!grenade_solid(server, nx, ny, nz)) {
        return 0;
    }

    int result = 1;
    if (fabsf(vel->x) > 1.1f || fabsf(vel->y) > 1.1f || fabsf(vel->z) > 1.1f) {
        result = 2;
    }

    long ox = (long) floorf(before.x);
    long oy = (long) floorf(before.y);
    long oz = (long) floorf(before.z);

    if (nz != oz && ((nx == ox && ny == oy) || !grenade_solid(server, nx, ny, oz))) {
        vel->z = -vel->z;
    } else if (nx != ox && ((ny == oy && nz == oz) || !grenade_solid(server, ox, ny, nz))) {
        vel->x = -vel->x;
    } else if (ny != oy && ((nx == ox && nz == oz) || !grenade_solid(server, nx, oy, nz))) {
        vel->y = -vel->y;
    }

    *pos = before;
    vel->x *= 0.36f;
    vel->y *= 0.36f;
    vel->z *= 0.36f;
    return result;
}
