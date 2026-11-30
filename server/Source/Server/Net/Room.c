// Copyright (c) 2026 ngspades contributors
// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * The match's room over Atyha (Room.h): the host side of
 * spec/atyha-v1.md, polled on the tick. The relays' WebSocket is
 * libdatachannel's own (the library WebRTC already links), so nothing new
 * is linked for it.
 */

#include <Server/EventLog.h>
#include <Server/Net/Room.h>
#include <Server/Net/WebRtc.h>
#include <Server/Profile.h>
#include <Server/Structs/ServerStruct.h>
#include <Util/Log.h>
#include <Util/Nanos.h>
#include <json-c/json.h>
#include <atyha.h>
#include <atyha_libdatachannel.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* the application id every client of ours joins with (atyha's `app`):
   a room of another game never answers ours */
#define ROOM_APP "ngspades"
/* no relay confirmed the room by then: the host is told (it may still open later) */
#define ROOM_OPEN_WAIT_NS (30ULL * 1000000000ULL)

static struct
{
    atyha_ws_backend* ws;
    atyha_host*       host;
    char               code[12];
    uint64_t           started;
    int                open;
    int                said_closed;
} room;

static void _log_open(void)
{
    char shown[16];
    atyha_code_display(room.code, shown);
    LOG_STATUS("Room %s open: friends join by its code %s", room.code, shown);
    evt_log(NULL, "room", "action=open code=%s", room.code);
}

void room_start(server_t* server)
{
    memset(&room, 0, sizeof room);
    if (!server->join_code[0]) {
        return;
    }
    snprintf(room.code, sizeof room.code, "%s", server->join_code);
    if (profile_is_075()) {
        LOG_WARNING("Room %s closed: the room is the 1.0 profile's (a 0.75 profile join needs a forwarded port)",
                    room.code);
        return;
    }
    if (webrtc_port() == 0) {
        LOG_WARNING("Room %s closed: WebRTC did not start", room.code);
        return;
    }
    room.ws = atyha_libdatachannel_backend_create(NULL);
    if (room.ws == NULL) {
        LOG_WARNING("Room %s closed: no WebSocket for the relays", room.code);
        return;
    }

    /* the friend uses the same STUN and TURN servers as this side */
    size_t              n_ice = 0;
    const webrtc_ice_t* list  = webrtc_ice_servers(&n_ice);
    const char*         urls[WEBRTC_MAX_ICE];
    atyha_ice_server   ice[WEBRTC_MAX_ICE];
    for (size_t i = 0; i < n_ice && i < WEBRTC_MAX_ICE; i++) {
        urls[i]             = list[i].url;
        ice[i].urls         = &urls[i];
        ice[i].url_count    = 1;
        ice[i].username     = list[i].username[0] ? list[i].username : NULL;
        ice[i].credential   = list[i].credential[0] ? list[i].credential : NULL;
    }

    /* what a friend sees before it joins: the match's name, map and mode */
    json_object* meta = json_object_new_object();
    json_object_object_add(meta, "name", json_object_new_string(server->server_name));
    json_object_object_add(meta, "map", json_object_new_string(server->map_name));
    json_object_object_add(meta, "mode", json_object_new_string(server->gamemode_name));
    json_object_object_add(meta, "max_players", json_object_new_int(server->protocol.max_players));
    json_object_object_add(meta, "protocol", json_object_new_string("1.0"));

    const char*        password = getenv("SP_JOIN_PASSWORD");
    atyha_host_config config;
    memset(&config, 0, sizeof config);
    config.app          = ROOM_APP;
    config.code         = room.code;
    config.password     = password != NULL ? password : "";
    config.meta         = json_object_to_json_string_ext(meta, JSON_C_TO_STRING_PLAIN | JSON_C_TO_STRING_NOSLASHESCAPE);
    config.ice          = n_ice > 0 ? ice : NULL;
    config.ice_count    = (int) (n_ice < WEBRTC_MAX_ICE ? n_ice : WEBRTC_MAX_ICE);
    config.transport.ws = room.ws;
    room.host           = atyha_host_create(&config);
    json_object_put(meta);
    if (room.host == NULL) {
        LOG_WARNING("Room %s closed: Atyha refused the room", room.code);
        atyha_libdatachannel_backend_destroy(room.ws);
        room.ws = NULL;
        return;
    }
    room.started = get_real_nanos();
    LOG_INFO("Room %s: opening on the public relays%s", room.code,
             password != NULL && *password ? " (with a password)" : "");
    evt_log(NULL, "room", "action=start code=%s password=%d", room.code, password != NULL && *password);
}

void room_poll(server_t* server)
{
    if (room.host == NULL) {
        return;
    }
    atyha_event ev;
    while (atyha_host_poll(room.host, atyha_now_ms(), &ev)) {
        switch (ev.type) {
            case ATYHA_EV_OPEN:
                room.open = 1;
                _log_open();
                break;
            case ATYHA_EV_OFFER: {
                char id[96];
                snprintf(id, sizeof id, "%s%s", ROOM_OFFER_PREFIX, ev.attempt);
                evt_log(NULL, "room", "action=offer attempt=%s", ev.attempt);
                /* no address yet: Net/WebRtc.c takes the friend's from ICE */
                webrtc_offer(server, id, ev.sdp, "");
                break;
            }
            case ATYHA_EV_LOG:
                LOG_DEBUG("Room: %s", ev.text);
                break;
            default:
                break;
        }
    }
    if (!room.open && !room.said_closed && get_real_nanos() - room.started > ROOM_OPEN_WAIT_NS) {
        room.said_closed = 1;
        LOG_WARNING("Room %s closed: no relay could be reached (still trying)", room.code);
        evt_log(NULL, "room", "action=unreached code=%s", room.code);
    }
}

void room_stop(void)
{
    if (room.host != NULL) {
        atyha_host_destroy(room.host);
    }
    if (room.ws != NULL) {
        atyha_libdatachannel_backend_destroy(room.ws);
    }
    memset(&room, 0, sizeof room);
}

int room_offer(const char* offer_id)
{
    return offer_id != NULL && strncmp(offer_id, ROOM_OFFER_PREFIX, sizeof ROOM_OFFER_PREFIX - 1) == 0;
}

void room_answer(const char* offer_id, const char* sdp)
{
    if (room.host != NULL && room_offer(offer_id)) {
        atyha_host_answer(room.host, offer_id + sizeof ROOM_OFFER_PREFIX - 1, sdp);
    }
}

void room_reject(const char* offer_id, const char* reason)
{
    if (room.host != NULL && room_offer(offer_id)) {
        atyha_host_reject(room.host, offer_id + sizeof ROOM_OFFER_PREFIX - 1, reason);
    }
}
