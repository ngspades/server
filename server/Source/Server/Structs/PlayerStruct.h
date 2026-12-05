/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#pragma once

#include <Server/Net/Conn.h>
#include <Server/Structs/CommandStruct.h>
#include <Server/Structs/GrenadeStruct.h>
#include <Server/Structs/IPStruct.h>
#include <Server/Structs/MapStruct.h>
#include <Server/Structs/MovementStruct.h>
#include <Server/Structs/TimerStruct.h>
#include <Util/Enums.h>
#include <Util/Queue.h>
#include <Util/Types.h>
#include <proto10/codec.h>
#include <stdint.h>
#include <uthash/uthash.h>

#define PLAYER_NAME_STRLEN 16

/* About one second of history at 60 Hz: the longest lag-compensation rewind. */
#define LAG_HISTORY_SIZE 64

typedef struct lag_sample {
    uint64_t   at;
    vector3f_t pos;
    uint8_t    alive;
} lag_sample_t;

#define DAMAGE_LOG_SIZE 8

typedef struct damage_log {
    uint8_t  attacker;
    uint16_t amount;
    uint64_t at;
} damage_log_t;

/* Token bucket for one kind of client input. */
typedef struct flood_bucket {
    float    tokens;
    uint64_t at;
    uint64_t window_at;
    unsigned dropped;
} flood_bucket_t;

typedef struct player {
    UT_hash_handle hh;
    queue_t*       map_queue;
    conn_t*        conn;
    grenade_t*     grenade;
    uint64_t       permissions;
    string_node_t* current_periodic_message;
    timers_t       timers;
    permissions_t  role_list[5];

    state_t                state;
    weapon_t               weapon;
    team_t                 team;
    tool_t                 item;
    weapon_default_clip_t  default_clip;
    weapon_default_reserve_t default_reserve;
    uint32_t kills, deaths, assists;
    uint32_t score, captures, shots, hits, blocks_placed;
    damage_log_t damage_log[DAMAGE_LOG_SIZE];
    uint8_t      damage_next;
    int          version_minor, version_major, version_revision;
    color_t      tool_color;
    int          hp;
    float        lastclimb;
    ip_t         ip;
    vector3f_t   locAtClick;
    movement_t   movement;
    vector3i_t   result_line[50];
    uint16_t     ups;
    char         client;
    uint8_t      id;
    uint8_t      respawn_time;
    uint8_t      grenades;
    uint16_t     blocks;
    uint8_t      weapon_reserve, weapon_clip, weapon_pellets;
    uint8_t      gun_hits;
    uint8_t      alive, input, allow_killing, allow_team_killing, muted, admin_muted, can_build, has_intel;
    uint8_t      squad;
    uint8_t      squad_team;

    /* Classes */
    uint8_t  klass;
    float    class_speed;
    float    class_sprint;
    float    class_water;
    float    jump_velocity;
    float    fall_dist;
    uint64_t rocket_at;
    uint8_t  drill_charges;
    uint64_t drill_at;

    uint8_t  flying;
    uint8_t  fly_up;
    uint8_t  p10_input_prev;
    float    move_scale;
    uint64_t item_at;
    uint8_t  alt_weapon;
    uint8_t  alt_clip;
    uint8_t  alt_reserve;
    uint8_t  alt_default_clip;
    uint8_t  alt_default_reserve;
    uint8_t  gun_slot;
    uint64_t swapped_at;
    uint64_t hurt_at;
    uint8_t  is_invisible;
    uint8_t  is_bot;
    uint8_t  spawn_rect_override;
    uint8_t  spawn_beside;
    uint8_t  flank_stage;
    float    flank_x, flank_y;
    uint8_t  welcome_sent;
    uint8_t  reloading;
    flood_bucket_t flood[3];
    uint8_t  periodic_delay_index;
    uint8_t  invalid_pos_count;
    uint64_t spawn_protected_until;

    /* Moderation and anticheat */
    uint64_t   afk_since;
    uint8_t    afk_last_flags;
    vector3f_t afk_last_orientation;
    uint8_t    afk_warned;
    float      grief_points;
    uint64_t   grief_decay_at;
    uint8_t    grief_warned;
#define ANTICHEAT_KINDS 8
    uint16_t   anticheat_count[ANTICHEAT_KINDS];
    uint64_t   anticheat_log_at[ANTICHEAT_KINDS];
    uint64_t   escape_since;
    uint8_t    escape_kind;
    uint8_t    escape_marked;
    lag_sample_t lag_history[LAG_HISTORY_SIZE];
    uint8_t    lag_next;
    uint8_t    lag_count;

    /* Input bits */
    uint8_t move_forward, move_backwards, move_left, move_right;
    uint8_t jumping, crouching, sneaking, sprinting;
    uint8_t primary_fire, secondary_fire;
    uint8_t airborne, wade, next_shot_invalid;

    /* Protocol and session */
    uint8_t protocol;
    uint8_t p10_state;
    uint8_t jetpack_equipped, jetpack_input, jetpack_input_refused;
    uint8_t  light_on;
    uint64_t light_at;
    uint8_t device_platform, device_input, device_family;
    uint8_t  high_jump, leap_charge;
    uint8_t  fast, slowed;
    uint64_t zombie_slow_until, zombie_leap_ready;
    uint8_t  jetpack_thrusting;
    float    jetpack_fuel;
    uint64_t p10_deadline;
    void*    p10_map_job;
    uint8_t  p10_announced, p10_entity_live, p10_entity_died, p10_last_team;
    uint32_t p10_last_kills, p10_last_deaths, p10_last_score, p10_last_ping;
    uint8_t  p10_last_flags;
    uint8_t  typing;
    uint64_t p10_ping_sent_at;
    p10_entity_item p10_last_entity;

    /* Mounts */
    uint32_t mount_entity;
    uint8_t  mount_seat;
    uint8_t  mount_vehicle;

    uint8_t  p10_map_quality;
    uint32_t p10_map_crc32;
    uint8_t  p10_nonce[128];
    size_t   p10_map_sent_bytes;
    uint32_t p10_map_sent_ticks;
    uint64_t p10_map_sent_at;
    uint32_t p10_host_status, p10_host_bots;

    /* Perks */
    uint8_t perk_points[P10_PERK_COUNT];
    uint8_t perk_inventory;
    uint8_t perk_granted;
    uint8_t perk_sent;
    uint8_t perk_sent_points;
    uint8_t perk_sent_inventory;
    uint8_t perk_sent_next;

    char name[PLAYER_NAME_STRLEN + 1];
    char os_info[255];
} player_t;
