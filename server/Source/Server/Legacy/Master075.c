/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

/*
 * Listing of this server on the classic 0.75 master servers.
 *
 * The masters speak ENet. The server dials out on a private host of its own,
 * sends one "listing" packet, then keeps the master told of the player count.
 * A changed name, map or mode is announced again by hanging up and dialling
 * back. Nothing here has a thread: master075_tick() is called from the game
 * tick, and the private host is never touched from anywhere else.
 */

#include <Server/EventLog.h>
#include <Server/Gamemodes/Gamemode.h>
#include <Server/Legacy/Master075.h>
#include <Server/Profile.h>
#include <Util/Enums.h>
#include <Util/Log.h>
#include <Util/Nanos.h>
#include <enet/enet.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MASTER_DEFAULT_ADDRESS "67.205.183.163:32886"
#define MASTER_DEFAULT_PORT    32886
#define MASTER_PROTOCOL        31
#define MASTER_MAX_PLAYERS     32
#define MASTER_SLOTS           4
#define MASTER_TEXT            128
#define MASTER_CHANNELS        2

#define MASTER_RETRY_NS    (30ull * NANO_IN_SECOND)
#define MASTER_COUNT_NS    ((uint64_t) NANO_IN_SECOND)
#define MASTER_REANNOUNCE  (5ull * NANO_IN_SECOND)
#define MASTER_STOP_NS     (NANO_IN_SECOND / 2ull)

/* longest strings the strictest classic master accepts */
#define CLIP_NAME 31
#define CLIP_MODE 7
#define CLIP_MAP  20

typedef enum { MS_IDLE, MS_CONNECTING, MS_LISTED, MS_LEAVING } link_state_t;

typedef struct {
    char         text[MASTER_TEXT];    /* the address as configured, for logs */
    ENetAddress  addr;
    link_state_t state;
    ENetPeer*    peer;
    uint64_t     retry_at;
    uint64_t     count_at;
    uint64_t     listed_at;
    int          sent_count;           /* -1: no count sent yet */
    char         announced[MASTER_TEXT]; /* "name|map|mode" of the last listing */
} master_t;

static struct {
    int       enabled;
    int       on;
    int       count;
    master_t  m[MASTER_SLOTS];
    ENetHost* host;
} G = {.enabled = 1};

/* [master075] address: given strings; cfg_count -1 means the key was absent */
static char cfg_addr[MASTER_SLOTS][MASTER_TEXT];
static int  cfg_count = -1;

void master075_configure(toml_table_t* root)
{
    G.enabled = 1;
    cfg_count = -1;
    if (root == NULL)
        return;
    toml_table_t* tab = toml_table_in(root, "master075");
    if (tab == NULL)
        return;

    toml_datum_t en = toml_bool_in(tab, "enabled");
    if (en.ok)
        G.enabled = en.u.b ? 1 : 0;

    toml_datum_t single = toml_string_in(tab, "address");
    if (single.ok) {
        snprintf(cfg_addr[0], sizeof cfg_addr[0], "%s", single.u.s);
        free(single.u.s);
        cfg_count = 1;
        return;
    }
    toml_array_t* arr = toml_array_in(tab, "address");
    if (arr == NULL)
        return;
    cfg_count = 0;
    int n = toml_array_nelem(arr);
    for (int i = 0; i < n; i++) {
        toml_datum_t el = toml_string_at(arr, i);
        if (!el.ok)
            continue;
        if (cfg_count < MASTER_SLOTS) {
            snprintf(cfg_addr[cfg_count], sizeof cfg_addr[cfg_count], "%s", el.u.s);
            cfg_count++;
        } else {
            LOG_WARNING("master075: more than %d addresses, %s is not announced to", MASTER_SLOTS, el.u.s);
        }
        free(el.u.s);
    }
}

/* "host" or "host:port" to an address; 0 on failure. Blocks on DNS, so it
   is only used while starting. */
static int resolve_master(const char* text, ENetAddress* out)
{
    char        host[MASTER_TEXT];
    unsigned    port  = MASTER_DEFAULT_PORT;
    const char* colon = strrchr(text, ':');
    size_t      hlen  = colon != NULL ? (size_t) (colon - text) : strlen(text);

    if (hlen == 0 || hlen >= sizeof host)
        return 0;
    memcpy(host, text, hlen);
    host[hlen] = '\0';

    if (colon != NULL) {
        const char* digits = colon + 1;
        char*       end    = NULL;
        if (*digits == '\0')
            return 0;
        for (const char* c = digits; *c != '\0'; c++) {
            if (*c < '0' || *c > '9')
                return 0;
        }
        unsigned long v = strtoul(digits, &end, 10);
        if (*end != '\0' || v < 1 || v > 65535)
            return 0;
        port = (unsigned) v;
    }

    memset(out, 0, sizeof *out);
    if (enet_address_set_host(out, ENET_ADDRESS_TYPE_IPV4, host) != 0)
        return 0;
    out->port = (enet_uint16) port;
    return 1;
}

static const char* mode_name_of(const server_t* server)
{
    const gamemode_ops_t* ops = gamemode_ops_of(server->protocol.current_gamemode);
    return (ops != NULL && ops->name != NULL) ? ops->name : server->gamemode_name;
}

static int max_players_of(const server_t* server)
{
    int max = server->protocol.max_players;
    return (max <= 0 || max > MASTER_MAX_PLAYERS) ? MASTER_MAX_PLAYERS : max;
}

static int players_of(const server_t* server)
{
    int n   = server->protocol.num_players;
    int max = max_players_of(server);
    return n > max ? max : n;
}

static void listing_key(const server_t* server, char* out, size_t size)
{
    snprintf(out, size, "%s|%s|%s", server->server_name, server->map_name, mode_name_of(server));
}

/* bytes of src to copy so that at most limit bytes go out and a UTF-8
   sequence is not cut in half */
static size_t clip_len(const char* src, size_t limit)
{
    size_t n = strlen(src);
    if (n <= limit)
        return n;
    n = limit;
    while (n > 0 && ((unsigned char) src[n] & 0xC0) == 0x80)
        n--;
    return n;
}

static void begin_connect(master_t* m, uint64_t now)
{
    m->peer = enet_host_connect(G.host, &m->addr, MASTER_CHANNELS, MASTER_PROTOCOL);
    if (m->peer == NULL) {
        m->state    = MS_IDLE;
        m->retry_at = now + MASTER_RETRY_NS;
        evt_log(NULL, "master075", "action=error master=%s why=no_peer", m->text);
        return;
    }
    m->state = MS_CONNECTING;
    evt_log(NULL, "master075", "action=connect master=%s", m->text);
}

static void send_listing(server_t* server, master_t* m, uint64_t now)
{
    const char* name = server->server_name;
    const char* mode = mode_name_of(server);
    const char* map  = server->map_name;
    size_t      ln   = clip_len(name, CLIP_NAME);
    size_t      lm   = clip_len(mode, CLIP_MODE);
    size_t      lp   = clip_len(map, CLIP_MAP);
    int         max  = max_players_of(server);
    size_t      total = 3 + ln + 1 + lm + 1 + lp + 1;
    uint8_t     buf[3 + CLIP_NAME + CLIP_MODE + CLIP_MAP + 3];

    buf[0] = (uint8_t) max;
    buf[1] = (uint8_t) (server->port & 0xFF);
    buf[2] = (uint8_t) (server->port >> 8);
    size_t at = 3;
    memcpy(buf + at, name, ln);
    at += ln;
    buf[at++] = 0;
    memcpy(buf + at, mode, lm);
    at += lm;
    buf[at++] = 0;
    memcpy(buf + at, map, lp);
    at += lp;
    buf[at++] = 0;
    (void) total;

    ENetPacket* pkt = enet_packet_create(buf, at, ENET_PACKET_FLAG_RELIABLE);
    if (pkt == NULL)
        return;
    if (enet_peer_send(m->peer, 0, pkt) != 0) {
        enet_packet_destroy(pkt);
        return;
    }

    listing_key(server, m->announced, sizeof m->announced);
    m->state      = MS_LISTED;
    m->listed_at  = now;
    m->sent_count = -1;

    char shown_name[CLIP_NAME + 1], shown_mode[CLIP_MODE + 1], shown_map[CLIP_MAP + 1];
    memcpy(shown_name, name, ln);
    shown_name[ln] = '\0';
    memcpy(shown_mode, mode, lm);
    shown_mode[lm] = '\0';
    memcpy(shown_map, map, lp);
    shown_map[lp] = '\0';

    LOG_STATUS("Announced to the 0.75 master %s as '%s' (%s on %s, port %u)", m->text, shown_name, shown_mode,
               shown_map, (unsigned) server->port);
    evt_log(NULL, "master075", "action=listed master=%s name=\"%s\" map=%s mode=%s port=%u max=%d", m->text,
            shown_name, shown_map, shown_mode, (unsigned) server->port, max);
}

static void send_count(const server_t* server, master_t* m, uint64_t now)
{
    int n = players_of(server);
    if (n == m->sent_count || now < m->count_at)
        return;
    uint8_t     b   = (uint8_t) n;
    ENetPacket* pkt = enet_packet_create(&b, 1, ENET_PACKET_FLAG_RELIABLE);
    if (pkt == NULL)
        return;
    if (enet_peer_send(m->peer, 0, pkt) != 0) {
        enet_packet_destroy(pkt);
        return;
    }
    m->sent_count = n;
    m->count_at   = now + MASTER_COUNT_NS;
    evt_log(NULL, "master075", "action=count master=%s players=%d", m->text, n);
}

static master_t* owner_of(const ENetPeer* peer)
{
    for (int i = 0; i < G.count; i++) {
        if (G.m[i].peer == peer)
            return &G.m[i];
    }
    return NULL;
}

void master075_start(server_t* server)
{
    if (!profile_is_075() || G.on)
        return;

    const char* env = getenv("SP_MASTER");
    if (env != NULL && strcmp(env, "0") == 0) {
        LOG_INFO("master075: not announced to the 0.75 masters (SP_MASTER=0)");
        return;
    }
    if (!G.enabled) {
        LOG_INFO("master075: not announced to the 0.75 masters ([master075] enabled = false)");
        return;
    }
    if (server->listen_private) {
        LOG_INFO("master075: not announced to the 0.75 masters (a listen server; --public lists it)");
        return;
    }

    int         want = cfg_count < 0 ? 1 : cfg_count;
    G.count          = 0;
    for (int i = 0; i < want; i++) {
        master_t* m    = &G.m[G.count];
        const char* t  = cfg_count < 0 ? MASTER_DEFAULT_ADDRESS : cfg_addr[i];
        memset(m, 0, sizeof *m);
        snprintf(m->text, sizeof m->text, "%s", t);
        if (!resolve_master(m->text, &m->addr)) {
            LOG_WARNING("master075: %s is not host:port of a reachable name: not announced there", m->text);
            evt_log(NULL, "master075", "action=error master=%s why=address", m->text);
            continue;
        }
        m->state      = MS_IDLE;
        m->sent_count = -1;
        G.count++;
    }
    if (G.count == 0)
        return;

    G.host = enet_host_create(ENET_ADDRESS_TYPE_IPV4, NULL, (size_t) G.count, MASTER_CHANNELS, 0, 0);
    if (G.host == NULL) {
        LOG_WARNING("master075: could not create an ENet host: not announced to the 0.75 masters");
        G.count = 0;
        return;
    }
    enet_host_compress_with_range_coder(G.host);

    G.on         = 1;
    uint64_t now = get_real_nanos();
    for (int i = 0; i < G.count; i++)
        begin_connect(&G.m[i], now);
}

static void drain_events(server_t* server, uint64_t now)
{
    ENetEvent ev;
    while (enet_host_service(G.host, &ev, 0) > 0) {
        master_t* m = owner_of(ev.peer);
        if (m == NULL) {
            if (ev.type == ENET_EVENT_TYPE_RECEIVE)
                enet_packet_destroy(ev.packet);
            continue;
        }
        switch (ev.type) {
        case ENET_EVENT_TYPE_CONNECT:
            evt_log(NULL, "master075", "action=connected master=%s", m->text);
            if (server->map_name[0] != '\0')
                send_listing(server, m, now);
            break;
        case ENET_EVENT_TYPE_DISCONNECT:
        case ENET_EVENT_TYPE_DISCONNECT_TIMEOUT: {
            int again = m->state == MS_LEAVING;
            if (!again) {
                int was_listed = m->state == MS_LISTED;
                if (was_listed)
                    LOG_WARNING("master075: connection to %s lost, trying again in 30 s", m->text);
                evt_log(NULL, "master075", "action=error master=%s why=%s data=%u", m->text,
                        was_listed ? "lost" : "no_answer", (unsigned) ev.data);
            }
            m->peer     = NULL;
            m->state    = MS_IDLE;
            m->retry_at = again ? 0 : now + MASTER_RETRY_NS;
            break;
        }
        case ENET_EVENT_TYPE_RECEIVE:
            enet_packet_destroy(ev.packet);
            break;
        default:
            break;
        }
    }
}

void master075_tick(server_t* server)
{
    if (!G.on)
        return;

    drain_events(server, get_real_nanos());

    uint64_t now = get_real_nanos();
    char     key[MASTER_TEXT];
    listing_key(server, key, sizeof key);
    int have_map = server->map_name[0] != '\0';

    for (int i = 0; i < G.count; i++) {
        master_t* m = &G.m[i];
        switch (m->state) {
        case MS_IDLE:
            if (now >= m->retry_at)
                begin_connect(m, now);
            break;
        case MS_CONNECTING:
            if (m->peer != NULL && m->peer->state == ENET_PEER_STATE_CONNECTED && have_map)
                send_listing(server, m, now);
            break;
        case MS_LISTED:
            if (!have_map)
                break;
            if (strcmp(key, m->announced) != 0 && now - m->listed_at >= MASTER_REANNOUNCE) {
                evt_log(NULL, "master075", "action=reannounce master=%s was=\"%s\" now=\"%s\"", m->text,
                        m->announced, key);
                enet_peer_disconnect(m->peer, 0);
                m->state = MS_LEAVING;
            } else {
                send_count(server, m, now);
            }
            break;
        default:
            break;
        }
    }
}

void master075_stop(server_t* server)
{
    (void) server;
    if (!G.on)
        return;

    int waiting = 0;
    for (int i = 0; i < G.count; i++) {
        master_t* m = &G.m[i];
        if (m->peer == NULL)
            continue;
        if (m->state == MS_LISTED || m->state == MS_LEAVING) {
            enet_peer_disconnect(m->peer, 0);
            waiting++;
        } else {
            enet_peer_reset(m->peer);
            m->peer = NULL;
        }
    }

    uint64_t began = get_real_nanos();
    while (waiting > 0 && get_real_nanos() - began < MASTER_STOP_NS) {
        ENetEvent ev;
        int       got = enet_host_service(G.host, &ev, 20);
        if (got <= 0)
            continue;
        if (ev.type == ENET_EVENT_TYPE_RECEIVE) {
            enet_packet_destroy(ev.packet);
        } else if (ev.type == ENET_EVENT_TYPE_DISCONNECT || ev.type == ENET_EVENT_TYPE_DISCONNECT_TIMEOUT) {
            master_t* m = owner_of(ev.peer);
            if (m != NULL) {
                evt_log(NULL, "master075", "action=left master=%s", m->text);
                m->peer = NULL;
                waiting--;
            }
        }
    }

    for (int i = 0; i < G.count; i++) {
        if (G.m[i].peer != NULL) {
            enet_peer_reset(G.m[i].peer);
            G.m[i].peer = NULL;
        }
    }
    enet_host_destroy(G.host);
    G.host  = NULL;
    G.on    = 0;
    G.count = 0;
}
