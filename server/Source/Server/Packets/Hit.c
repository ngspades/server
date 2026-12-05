/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */
#include <Server/Anticheat.h>
#include <Server/Classes.h>
#include <Server/EventLog.h>
#include <Server/GameApi.h>
#include <Server/Gamemodes/Gamemode.h>
#include <Server/LagComp.h>
#include <Server/Packets/Packets.h>
#include <Server/Packets/ReceivePackets.h>
#include <Server/Plugins.h>
#include <Server/Proto10/Bridge.h>
#include <Server/Proto10/Mount.h>
#include <Server/Server.h>
#include <Server/SpawnProtect.h>
#include <Util/Checks/PositionChecks.h>
#include <Util/Checks/TimeChecks.h>
#include <Util/Checks/VectorChecks.h>
#include <Util/Enums.h>
#include <Util/Log.h>
#include <Util/Nanos.h>
#include <Util/Physics.h>
#include <Util/Weapon.h>
#include <classes/classes.h>
#include <string.h>
#include <uthash/uthash.h>

#define MELEE_DAMAGE_DEFAULT 80
#define RESPAWN_SECONDS      5
#define MELEE_FLAG           2 /* marker handed to send_set_hp for spade hits */

/* Everything the refusal rules need to look at, gathered once. */
typedef struct {
    server_t*  server;
    player_t*  shooter;
    player_t*  target;
    vector3f_t from, facing, aim;
    uint8_t    last_round;
} hit_ctx_t;

typedef struct {
    int (*broken)(const hit_ctx_t*);
    const char* label;
} hit_rule_t;

static int _rule_invalidated(const hit_ctx_t* c) { return c->shooter->next_shot_invalid; }
static int _rule_idle(const hit_ctx_t* c) { return !c->shooter->primary_fire && !c->last_round; }
static int _rule_reloading(const hit_ctx_t* c) { return c->shooter->reloading; }
static int _rule_dry(const hit_ctx_t* c) { return c->shooter->item == TOOL_GUN && c->shooter->weapon_pellets == 0; }
static int _rule_tool(const hit_ctx_t* c) { return c->shooter->item != TOOL_GUN && c->shooter->item != TOOL_SPADE; }
static int _rule_dead(const hit_ctx_t* c) { return !c->shooter->alive || !c->target->alive; }
static int _rule_friendly(const hit_ctx_t* c)
{
    return c->shooter->team == c->target->team && !c->shooter->allow_team_killing;
}
static int _rule_pvp_off(const hit_ctx_t* c) { return !c->shooter->allow_killing || !c->server->global_ak; }
static int _rule_off_target(const hit_ctx_t* c)
{
    return !physics_validate_hit(c->from, c->facing, c->aim, lagcomp_hit_tolerance());
}

/* Ordered: the first rule that is broken names the refusal. */
static const hit_rule_t HIT_RULES[] = {
    {_rule_invalidated, "shot_invalidated"},
    {_rule_idle, "not_firing"},
    {_rule_reloading, "reloading"},
    {_rule_dry, "no_pellets"},
    {_rule_tool, "wrong_tool"},
    {_rule_dead, "dead"},
    {_rule_friendly, "same_team"},
    {_rule_pvp_off, "killing_disabled"},
    {_rule_off_target, "not_aimed_at_target"},
};

/* Works out why allow_shot said no, for the event log. The swing timer is
 * already spent by then, so when no rule is broken the answer is a guess
 * that depends on the tool in hand. */
static const char* _hit_refusal(server_t* server, player_t* player, player_t* hit_player, vector3f_t shot_pos,
                                vector3f_t shot_orien, vector3f_t aim_pos, uint8_t last_round)
{
    const hit_ctx_t ctx = {server, player, hit_player, shot_pos, shot_orien, aim_pos, last_round};

    for (size_t n = 0; n < sizeof HIT_RULES / sizeof HIT_RULES[0]; n++) {
        if (HIT_RULES[n].broken(&ctx)) {
            return HIT_RULES[n].label;
        }
    }
    if (player->item == TOOL_SPADE) {
        return "melee_too_fast_or_wall";
    }
    return "terrain_in_the_way";
}

/* Damage by body part for guns that scale with where they land. */
typedef struct {
    int head, torso, limb;
} damage_scale_t;

static const damage_scale_t SCALE_SMG     = {75, 29, 18};
static const damage_scale_t SCALE_SHOTGUN = {37, 27, 16};

static int _scaled(const damage_scale_t* sc, uint8_t part)
{
    if (part == HIT_TYPE_HEAD) {
        return sc->head;
    }
    return part == HIT_TYPE_TORSO ? sc->torso : sc->limb;
}

/* Works out how much a gun hit takes off and whether it is flagged as a
 * headshot. A zero result means this weapon/part does nothing here. */
static int _gun_damage(server_t* server, player_t* shooter, uint8_t hit_type, int* damage, uint8_t* kill_flag)
{
    *kill_flag = (hit_type == HIT_TYPE_HEAD);

    const int body_hit = hit_type != HIT_TYPE_MELEE;
    damage_scale_t revolver;

    switch ((int) shooter->weapon) {
        case WEAPON_SMG:
            *damage = _scaled(&SCALE_SMG, hit_type);
            return body_hit;
        case WEAPON_SHOTGUN:
            *damage = _scaled(&SCALE_SHOTGUN, hit_type);
            return body_hit;
        case GAME_WEAPON_REVOLVER:
            revolver.head  = GAME_REVOLVER_HEAD;
            revolver.torso = GAME_REVOLVER_TORSO;
            revolver.limb  = GAME_REVOLVER_LIMB;
            *damage        = _scaled(&revolver, hit_type);
            return body_hit;
        case WEAPON_RIFLE:
            /* headshots are a kill, decided by the caller */
            if (!body_hit || hit_type == HIT_TYPE_HEAD) {
                return 0;
            }
            if (classes_of(server, shooter) != NULL) {
                *damage = GAME_SNIPER_BODY;
            } else {
                *damage = (hit_type == HIT_TYPE_TORSO) ? 49 : 33;
            }
            return 1;
        default: return 0;
    }
}

/* Reasons a hit cannot even be considered because of vehicles. */
static const char* _vehicle_refusal(player_t* shooter, player_t* target)
{
    if (mount_mounted(shooter)) {
        return "mounted";
    }
    if (mount_in_vehicle(target)) {
        return "in_vehicle";
    }
    return NULL;
}

/* Applies the damage once a hit has been accepted. */
static void _apply_hit(server_t* server, player_t* player, player_t* victim, uint8_t hit_type, vector3f_t origin)
{
    if (hit_type == HIT_TYPE_MELEE) {
        /* the gun branch below does nothing for melee, so order does not matter */
        int custom = classes_melee(server, player);
        send_set_hp(server, player, victim, custom <= 0 ? MELEE_DAMAGE_DEFAULT : custom, 1, MELEE_FLAG,
                    RESPAWN_SECONDS, 0, origin);
        return;
    }

    if (player->weapon == WEAPON_RIFLE && hit_type == HIT_TYPE_HEAD) {
        send_kill_action_packet(server, player, victim, 1, RESPAWN_SECONDS, 0);
        return;
    }

    int     points = 0;
    uint8_t flag   = 0;
    if (_gun_damage(server, player, hit_type, &points, &flag)) {
        send_set_hp(server, player, victim, points, 1, flag, RESPAWN_SECONDS, 0, origin);
    }
}

void game_player_hit(server_t* server, player_t* player, uint8_t hit_player_id, uint8_t hit_type)
{
    player_t* victim = NULL;
    HASH_FIND(hh, server->players, &hit_player_id, sizeof hit_player_id, victim);
    if (victim == NULL) {
        LOG_WARNING("Player %s (#%hhu) hit player who doesn't exist (#%hhu)", player->name, player->id,
                    hit_player_id);
        return;
    }

    const char* veto = _vehicle_refusal(player, victim);
    if (veto != NULL) {
        evt_log(player, "hit_refused", "target=%s why=%s", victim->name, veto);
        return;
    }

    /* geometry of the shot as it was when fired; the target is rewound to
       where the shooter saw it */
    vector3f_t shot_pos     = player->movement.position;
    vector3f_t shot_eye_pos = player->movement.eye_pos;
    vector3f_t hit_pos      = victim->movement.position;
    vector3f_t aim_pos      = hit_pos;
    lagcomp_rewind(server, player, victim, &aim_pos);
    vector3f_t shot_orien = player->movement.forward_orientation;
    float      distance   = (float) distance_in_2d(shot_pos, hit_pos);
    long       x = 0, y = 0, z = 0;

    uint64_t now = get_nanos();

    int on_gun       = player->item == TOOL_GUN;
    int clip_is_dry  = on_gun && player->weapon_clip == 0;
    int clip_expired = clip_is_dry
                    && diff_is_older_then_dont_update(now, player->timers.since_last_weapon_input,
                                                      get_player_weapon_delay_nano(player));
    /* a hit that lands after the emptying round's own interval is too late */
    if (player->sprinting || clip_expired) {
        evt_log(player, "hit_refused", "target=%s why=%s", victim->name, player->sprinting ? "sprinting" : "empty_clip");
        return;
    }
    uint8_t last_round = clip_is_dry;

    if (hit_type != HIT_TYPE_MELEE && (gamemode_player_rules(server, player) & GM_RULE_NO_GUN)) {
        evt_log(player, "hit_refused", "target=%s why=mode", victim->name);
        return;
    }
    if (!plugins_on_hit(server, player, victim, hit_type)) {
        return;
    }

    now = get_nanos();
    if (!allow_shot(server, player, victim, now, distance, &x, &y, &z, shot_pos, shot_orien, aim_pos, shot_eye_pos,
                    last_round)) {
        const char* why = _hit_refusal(server, player, victim, shot_pos, shot_orien, aim_pos, last_round);
        evt_log(player, "hit_refused", "target=%s why=%s", victim->name, why);
        int reportable = !strcmp(why, "not_aimed_at_target") || !strcmp(why, "shot_invalidated");
        if (reportable) {
            anticheat_report(server, player, ANTICHEAT_HIT, 1, why);
        }
        return;
    }

    /* shooting forfeits the shooter's own spawn protection */
    spawnprotect_clear(player);
    if (player->team != victim->team && spawnprotect_active(victim)) {
        evt_log(player, "hit_refused", "target=%s why=spawn_protect", victim->name);
        proto10_bridge_hit_protected(player, victim);
        return;
    }

    player->shots++;
    if (player->item == TOOL_GUN && player->weapon_pellets != 0) {
        player->weapon_pellets--;
    }

    _apply_hit(server, player, victim, hit_type, shot_pos);
}

void receive_hit_packet(server_t* server, player_t* player, stream_t* data)
{
    uint8_t target_id = stream_read_u8(data);
    uint8_t part      = stream_read_u8(data);
    game_player_hit(server, player, target_id, part);
}
