/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#pragma once

#include <Util/Types.h>

/* Per-player stamps (game clock, ns); 0 means never. */
typedef struct timers {
    uint64_t time_since_last_wu;
    uint64_t since_last_base_enter;
    uint64_t since_last_base_enter_restock;
    uint64_t start_of_respawn_wait;
    uint64_t since_last_shot;
    uint64_t since_previous_shot;
    uint64_t since_last_block_dest_with_gun;
    uint64_t gun_hit_due;
    uint64_t since_last_block_dest;
    uint64_t since_last_block_plac;
    uint64_t since_last_3block_dest;
    uint64_t since_last_grenade_thrown;
    uint64_t since_last_weapon_input;
    uint64_t since_reload_start;
    uint64_t since_last_primary_weapon_input;
    uint64_t since_last_message;
    uint64_t since_possible_spade_nade;
    uint64_t since_periodic_message;
    uint64_t since_last_intel_tent_check;
    uint64_t during_noclip_period;
    uint64_t since_last_water_damage;
} timers_t;

typedef struct global_timers {
    uint64_t update_time;
    uint64_t last_update_time;
    uint64_t time_since_start;
    float    time_since_start_simulated;
} global_timers_t;
