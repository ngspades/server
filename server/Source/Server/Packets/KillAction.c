/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */
#include <Server/Assists.h>
#include <Server/Conduct.h>
#include <Server/EventLog.h>
#include <Server/Gamemodes/Gamemode.h>
#include <Server/Legacy/Wire075.h>
#include <Server/Packets/Packets.h>
#include <Server/Plugins.h>
#include <Server/Profile.h>
#include <Server/Proto10/Bridge.h>
#include <Server/Server.h>
#include <Util/Nanos.h>
#include <Util/Weapon.h>
#include <classes/classes.h>
#include <time.h>

typedef struct {
    int reserve, clip;               /* ammunition handed out right now */
    int default_reserve, default_clip; /* what later resupplies refill to */
} loadout_t;

static const loadout_t LOADOUT_SNIPER  = {GAME_SNIPER_RESERVE, GAME_SNIPER_CLIP, GAME_SNIPER_RESERVE, GAME_SNIPER_CLIP};
static const loadout_t LOADOUT_RIFLE   = {50, 10, RIFLE_DEFAULT_RESERVE, RIFLE_DEFAULT_CLIP};
static const loadout_t LOADOUT_SMG     = {120, 30, SMG_DEFAULT_RESERVE, SMG_DEFAULT_CLIP};
static const loadout_t LOADOUT_SHOTGUN = {48, 6, SHOTGUN_DEFAULT_RESERVE, SHOTGUN_DEFAULT_CLIP};

/* Pick the ammunition set matching the gun a dead player will come back with;
 * NULL when the weapon is not one that gets a refill. */
static const loadout_t* _loadout_for(player_t* p)
{
    switch (p->weapon) {
        case WEAPON_RIFLE: return weapon_is_sniper(p) ? &LOADOUT_SNIPER : &LOADOUT_RIFLE;
        case WEAPON_SMG: return &LOADOUT_SMG;
        case WEAPON_SHOTGUN: return &LOADOUT_SHOTGUN;
        default: return NULL;
    }
}

static void _refill_for_respawn(player_t* p)
{
    const loadout_t* kit = _loadout_for(p);
    if (kit == NULL) {
        return;
    }
    p->weapon_reserve  = kit->reserve;
    p->weapon_clip     = kit->clip;
    p->default_reserve = kit->default_reserve;
    p->default_clip    = kit->default_clip;
}

/* What happens after the victim has been announced dead: bookkeeping that
 * only applies to a genuine death (not a hidden/invisible removal). */
static void _record_death(player_t* killer, player_t* victim, uint8_t wait_seconds)
{
    if (killer != victim) {
        killer->kills++;
    }
    victim->deaths++;
    victim->alive                        = 0;
    victim->respawn_time                 = wait_seconds;
    victim->timers.start_of_respawn_wait = get_game_seconds();
    victim->state                        = STATE_WAITING_FOR_RESPAWN;
    _refill_for_respawn(victim);
}

void send_kill_action_packet(server_t* server, player_t* killer, player_t* player, uint8_t killReason,
                             uint8_t respawnTime, uint8_t makeInvisible)
{
    if (player->alive == 0 || server->protocol.num_players == 0) {
        return;
    }

    evt_death(player, killer, killReason);
    proto10_bridge_kill(server, killer, player, killReason, respawnTime);

    /* send before the hooks below run, so clients see the kill ahead of any
       intel drop they cause */
    if (profile_is_075()) {
        legacy_send_kill_action(server, killer, player, killReason, respawnTime, makeInvisible);
    }

    int counts_as_death = makeInvisible == 0 && player->is_invisible == 0;

    if (counts_as_death && gamemode_has(server, GM_FEAT_ASSISTS)) {
        assists_on_kill(server, killer, player);
    }

    /* conduct has to look at teams before the gamemode: zombie mode switches
       the victim to the killer's side, and that is not a team kill */
    conduct_on_kill(server, killer, player);
    gamemode_player_killed(server, killer, player);
    plugins_on_kill(server, killer, player, killReason);
    gamemode_player_out(server, player);

    if (counts_as_death) {
        _record_death(killer, player, respawnTime);
    }
}
