/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */
#include <Server/Anticheat.h>
#include <Server/EventLog.h>
#include <Server/GameApi.h>
#include <Server/Gamemodes/Gamemode.h>
#include <Server/Legacy/Wire075.h>
#include <Server/Packets/ReceivePackets.h>
#include <Server/Plugins.h>
#include <Server/Profile.h>
#include <Server/Proto10/Bridge.h>
#include <Server/Proto10/Entities.h>
#include <Server/Proto10/Mount.h>
#include <Server/Server.h>
#include <Server/Staff.h>
#include <Util/Alloc.h>
#include <Util/Checks/PlayerChecks.h>
#include <Util/Checks/PositionChecks.h>
#include <Util/Checks/TimeChecks.h>
#include <Util/Checks/VectorChecks.h>
#include <Util/Enums.h>
#include <Util/Log.h>
#include <Util/Nanos.h>
#include <Util/Notice.h>
#include <math.h>
#include <stdlib.h>
#include <uthash/utlist.h>

#define THROW_GAP_NS        (450 * NANO_IN_MILLI) /* a little under 500: packets arrive in bunches */
#define SPADE_NADE_GAP_NS   (1000 * NANO_IN_MILLI)
#define MAX_FUSE            3.0f
#define MAX_RELATIVE_SPEED  2.0f

/* Records a refused throw and, for 1.0 clients (which have already spent the
 * grenade locally), tells them; 0.75 clients are left uninformed. */
static void _throw_refused(server_t* server, player_t* player, const char* why)
{
    evt_log(player, "grenade", "action=refused why=%s", why);

    int can_notify = !profile_is_075() && player->conn != NULL;
    if (can_notify) {
        const char* msg[2] = {"grenade-refused", why};
        proto10_bridge_generic(server, player, 2, msg);
    }
}

/* Limit how fast the grenade moves relative to its thrower: the excess over
 * MAX_RELATIVE_SPEED is scaled away. */
static vector3f_t _cap_velocity(vector3f_t thrown, vector3f_t own)
{
    vector3f_t delta = {thrown.x - own.x, thrown.y - own.y, thrown.z - own.z};
    float      speed = sqrtf(delta.x * delta.x + delta.y * delta.y + delta.z * delta.z);
    if (!(speed > MAX_RELATIVE_SPEED)) {
        return thrown;
    }
    float shrink = MAX_RELATIVE_SPEED / speed;
    delta.x *= shrink;
    delta.y *= shrink;
    delta.z *= shrink;
    thrown.x = delta.x + own.x;
    thrown.y = delta.y + own.y;
    thrown.z = delta.z + own.z;
    return thrown;
}

/* Checks that must pass before a throw is even looked at. Returns 1 when the
 * player may throw; otherwise the refusal has been reported (or silently
 * dropped) already. */
static int _may_throw(server_t* server, player_t* player, uint64_t now)
{
    if (gamemode_player_rules(server, player) & GM_RULE_NO_GRENADE) {
        return 0;
    }
    if (mount_mounted(player)) {
        evt_log(player, "grenade", "action=refused why=mounted");
        return 0;
    }
    if (player->item != TOOL_GRENADE) {
        send_server_notice(player, 0, "InstaSuicideNade detected. Grenade ineffective");
        send_message_to_staff(server, "Player %s (#%hhu) tried to use InstaSpadeNade", player->name, player->id);
        return 0;
    }

    const char* why = NULL;
    if (player->sprinting) {
        why = "sprinting";
    } else if (!diff_is_older_then(now, &player->timers.since_last_grenade_thrown, THROW_GAP_NS)) {
        why = "rate";
    } else if (!diff_is_older_then_dont_update(now, player->timers.since_possible_spade_nade, SPADE_NADE_GAP_NS)) {
        why = "spade_nade";
    }
    if (why != NULL) {
        _throw_refused(server, player, why);
        return 0;
    }

    if (player->grenades == 0) {
        return 0;
    }
    if (plugins_on_grenade(server, player)) {
        return 1;
    }
    _throw_refused(server, player, "plugin");
    return 0;
}

/* Rejects non-finite numbers from the packet; position/velocity problems are
 * also reported to the anticheat. */
static int _payload_sane(server_t* server, player_t* player, float fuse, vector3f_t position, vector3f_t velocity)
{
    if (!isfinite(fuse)) {
        return 0;
    }
    if (valid_vec3f(position) && valid_vec3f(velocity)) {
        return 1;
    }
    anticheat_report(server, player, ANTICHEAT_GRENADE, 0, valid_vec3f(position) ? "velocity" : "position");
    return 0;
}

void game_player_throw_grenade(server_t* server, player_t* player, float fuse, vector3f_t position,
                               vector3f_t velocity)
{
    uint64_t now = get_nanos();
    if (!_may_throw(server, player, now)) {
        return;
    }
    if (!_payload_sane(server, player, fuse, position, velocity)) {
        return;
    }

    grenade_t* nade = ng_calloc(1, sizeof *nade);
    nade->fuse      = (fuse < MAX_FUSE) ? fuse : MAX_FUSE;
    nade->position  = position;
    nade->velocity  = _cap_velocity(velocity, player->movement.velocity);

    /* thrown from outside the map: kept on the books but never announced */
    int announce = valid_pos_v3f(server, position)
                || (valid_pos_v3f_below_z(server, position) && player->movement.position.z < 0);
    if (announce) {
        nade->sent            = 1;
        nade->time_since_sent = now;
    }

    DL_APPEND(player->grenade, nade);

    if (nade->sent && profile_is_075()) {
        legacy_send_grenade(server, player, nade->fuse, nade->position, nade->velocity);
    }
    proto10_entities_grenade_thrown(server, player, nade);
    player->grenades--;
}

void receive_grenade_packet(server_t* server, player_t* player, stream_t* data)
{
    uint8_t    claimed_id = stream_read_u8(data);
    float      fuse       = stream_read_f(data);
    vector3f_t at         = {0};
    vector3f_t speed      = {0};
    at.x                  = stream_read_f(data);
    at.y                  = stream_read_f(data);
    at.z                  = stream_read_f(data);
    speed.x               = stream_read_f(data);
    speed.y               = stream_read_f(data);
    speed.z               = stream_read_f(data);

    if (claimed_id != player->id) {
        LOG_WARNING("Player %s (#%hhu) threw a grenade with id #%hhu", player->name, player->id, claimed_id);
    }
    game_player_throw_grenade(server, player, fuse, at, speed);
}
