/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */
#include <Server/LagComp.h>
#include <Server/Packets/Packets.h>
#include <Util/Checks/TimeChecks.h>
#include <Util/Enums.h>
#include <Util/Nanos.h>
#include <Util/Physics.h>

#define SPADE_SWING_GAP_NS (100 * NANO_IN_MILLI)

/* The one question every claimed hit must pass. Conditions are tested left
 * to right and stop at the first failure: the spade test consumes the swing
 * timer, so it must not run before the cheaper tests have passed. */
uint8_t allow_shot(server_t* server, player_t* player, player_t* player_hit, uint64_t time_now, float distance,
                   long* x, long* y, long* z, vector3f_t shot_pos, vector3f_t shot_orien, vector3f_t hit_pos,
                   vector3f_t shot_eye_pos, uint8_t last_round)
{
    /* the shot that followed a cancelled reload is void, once */
    if (player->next_shot_invalid) {
        player->next_shot_invalid = 0;
        return 0;
    }

    /* the trigger must be down (or have just emptied the clip) and no reload running */
    if (!(player->primary_fire || last_round) || player->reloading != 0) {
        return 0;
    }

    /* tool: a spade that swings at most every 100 ms, or a raised gun with rounds */
    int spade_ok = player->item == TOOL_SPADE
                && diff_is_older_then(time_now, &player->timers.since_last_shot, SPADE_SWING_GAP_NS);
    int gun_ok   = !spade_ok && player->item == TOOL_GUN && player->weapon_pellets != 0
                && player_gun_raised(player, time_now);
    if (!spade_ok && !gun_ok) {
        return 0;
    }

    if (!player->alive || !player_hit->alive) {
        return 0;
    }
    if (player->team == player_hit->team && !player->allow_team_killing) {
        return 0;
    }
    if (!player->allow_killing || !server->global_ak) {
        return 0;
    }

    if (!physics_validate_hit(shot_pos, shot_orien, hit_pos, lagcomp_hit_tolerance())) {
        return 0;
    }

    /* line of sight, from the eye and then from one block lower (ledges) */
    if (physics_cast_ray(server, shot_eye_pos.x, shot_eye_pos.y, shot_eye_pos.z, shot_orien.x, shot_orien.y,
                         shot_orien.z, distance, x, y, z) == 0) {
        return 1;
    }
    return physics_cast_ray(server, shot_eye_pos.x, shot_eye_pos.y, shot_eye_pos.z - 1, shot_orien.x, shot_orien.y,
                            shot_orien.z, distance, x, y, z) == 0;
}
