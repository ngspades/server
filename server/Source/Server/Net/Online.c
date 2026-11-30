// Copyright (c) 2026 ngspades contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include <Server/EventLog.h>
#include <Server/Gamemodes/Gamemode.h>
#include <Server/Net/Online.h>
#include <Server/Ping.h>
#include <Server/Player.h>
#include <Server/Profile.h>
#include <Server/Structs/ServerStruct.h>
#include <Util/DataDir.h>
#include <Util/Log.h>
#include <Util/Nanos.h>
#include <json-c/json.h>
#include <ngnet/ngnet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <tomlc99/toml.h>
#ifdef _WIN32
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#endif

#define MASTER_KEY_FILE   "master.key" /* in the data folder; [master] key_file, SP_MASTER_KEY */
#define WEBRTC_CERT_FILE  "webrtc.pem" /* the DTLS certificate and its key, in the data folder */
#define MASTER_075_MAX_PLAYERS 32 /* the 0.75 profile's row, as the public 0.75 list */
/* the list's info object (the players, the teams) is rebuilt at this pace
   between two changes of the name, map, mode and player count */
#define INFO_PERIOD_NS (5ULL * NANO_IN_SECOND)
/* the master's token key counts as fresh this long (see master_token_needed) */
#define MASTER_TOKEN_TRUST_S 120

static struct
{
    server_t* server;
    int       running;
    /* connect tokens: 0 off, 1 from the internet, 2 from local addresses
       too (SP_CONNECT_TOKENS=all, tests on one machine) */
    int      tokens;
    char     state[256]; /* what the list shows: a change of it refreshes the info at once */
    uint64_t info_at;    /* real nanos of the last info */
} online;

/* ---- ngnet's log and events into the game's ---- */

static void _on_log(int level, const char* line)
{
    switch (level) {
        case NGNET_LOG_ERROR:
            LOG_ERROR("%s", line);
            break;
        case NGNET_LOG_WARN:
            LOG_WARNING("%s", line);
            break;
        default:
            LOG_INFO("%s", line);
            break;
    }
}

static void _on_event(const char* name, const char* fields)
{
    evt_log(NULL, name, "%s", fields);
}

/* ---- the config ---- */

/* one item of a comma separated ICE list into out, with the key's scheme when
   it has none ("host:3478" under turn is "turn:host:3478"): ngnet takes one
   list for every TURN server, the scheme says which kind each one is */
static void _on_ice_list_add(char* out, size_t size, const char* scheme, const char* csv)
{
    while (csv != NULL && *csv != '\0') {
        const char* comma = strchr(csv, ',');
        size_t      len   = comma != NULL ? (size_t) (comma - csv) : strlen(csv);
        const char* item  = csv;
        while (len > 0 && (*item == ' ' || *item == '\t')) {
            item++;
            len--;
        }
        while (len > 0 && (item[len - 1] == ' ' || item[len - 1] == '\t')) {
            len--;
        }
        if (len > 0) {
            int has = !strncmp(item, "stun:", 5) || !strncmp(item, "stuns:", 6) || !strncmp(item, "turn:", 5) ||
                      !strncmp(item, "turns:", 6);
            size_t at = strlen(out);
            int    n  = has ? snprintf(out + at, size - at, "%s%.*s", at ? "," : "", (int) len, item)
                            : snprintf(out + at, size - at, "%s%s:%.*s", at ? "," : "", scheme, (int) len, item);
            if (n < 0 || (size_t) n >= size - at) {
                out[at] = '\0';
                LOG_WARNING("webrtc: ICE server %.*s is too long or too many, left out", (int) len, item);
            }
        }
        csv = comma != NULL ? comma + 1 : NULL;
    }
}

/* [webrtc] <key>: a string (a comma separated list) or an array of them,
   joined into out as one list; 1 when the key was there */
static int _on_ice_key(toml_table_t* t, const char* key, char* out, size_t size)
{
    toml_datum_t d = toml_string_in(t, key);
    if (d.ok) {
        snprintf(out, size, "%s", d.u.s);
        free(d.u.s);
        return 1;
    }
    toml_array_t* a = toml_array_in(t, key);
    if (a == NULL) {
        return 0;
    }
    out[0]    = '\0';
    size_t at = 0;
    for (int i = 0; i < toml_array_nelem(a); i++) {
        toml_datum_t s = toml_string_at(a, i);
        if (s.ok) {
            int n = snprintf(out + at, size - at, "%s%s", at ? "," : "", s.u.s);
            if (n > 0 && at + (size_t) n < size) {
                at += (size_t) n;
            }
            free(s.u.s);
        }
    }
    return 1;
}

static void _on_env_copy(const char* name, char* out, size_t size)
{
    const char* env = getenv(name);
    if (env != NULL) {
        snprintf(out, size, "%s", env);
    }
}

static const char* _on_mode_name(server_t* server)
{
    const gamemode_ops_t* ops = gamemode_ops_of((uint8_t) server->protocol.current_gamemode);
    return ops != NULL ? ops->name : server->gamemode_name;
}

/* what the list shows (and what ngnet announces on a change) */
static void _on_state(server_t* server, char* out, size_t size, int* players, int* max_players)
{
    /* bots count, as on the 0.75 list and in HELLOLAN; info says how many.
       A 0.75 server shows the classic limit of 32, as on the public list */
    int n = server->protocol.num_players, max = server->protocol.max_players;
    if (profile_is_075() && max > MASTER_075_MAX_PLAYERS) {
        max = MASTER_075_MAX_PLAYERS;
    }
    if (n > max) {
        n = max;
    }
    *players     = n;
    *max_players = max;
    snprintf(out, size, "%s|%s|%s|%d|%d", server->server_name, server->map_name, _on_mode_name(server), n, max);
}

/* ngnet_set_info with what the list shows now; `info_json` (the HELLOINFO
   answer, ping_info) is rebuilt when that changed or now and then */
static void _on_publish(server_t* server, int force)
{
    char state[sizeof online.state];
    int  players, max_players;
    _on_state(server, state, sizeof state, &players, &max_players);
    uint64_t now     = get_real_nanos();
    int      changed = strcmp(state, online.state) != 0;
    if (!force && !changed && now - online.info_at < INFO_PERIOD_NS) {
        return;
    }
    snprintf(online.state, sizeof online.state, "%s", state);
    online.info_at = now;
    json_object* info = ping_info(server);
    ngnet_info_t i    = {
           .name            = server->server_name,
           .map             = server->map_name,
           .mode            = _on_mode_name(server),
           /* the profile's protocol: the master's row says it as game_version and
              gives a 0.75 server the classic aos://<word>:port identifier, so the
              client's merge replaces the public 0.75 list's row of the same
              server with ours (docs/plan-075-server.md 8.6) */
           .protocol        = profile_is_075() ? "0.75" : "1.0",
           .players_current = players,
           .players_max     = max_players,
           .info_json       = json_object_to_json_string_ext(info, JSON_C_TO_STRING_PLAIN | JSON_C_TO_STRING_NOSLASHESCAPE),
    };
    ngnet_set_info(&i);
    json_object_put(info);
}

/* ---- the game's policy ---- */

/* a browser's offer from a master: the ban and the full checks the WebRTC
   transport made itself, now the game's. *reason is shown to the player */
static int _on_offer(void* user, const char* ip, const char** reason)
{
    server_t* server = user;
    if (server->protocol.num_players >= server->protocol.max_players) {
        *reason = "server full";
        return 1;
    }
    /* a room's offer has no address yet (it came through Atyha's relays):
       ngnet asks again with the one ICE found, at the friend's "connect" */
    if (*ip == '\0') {
        return 0;
    }
    /* the browser's address as the ban check reads a connection's */
    conn_t  probe;
    uint8_t ip4[4] = {0, 0, 0, 0};
    int     v4     = sscanf(ip, "%hhu.%hhu.%hhu.%hhu", &ip4[0], &ip4[1], &ip4[2], &ip4[3]) == 4;
    memset(&probe, 0, sizeof probe);
    probe.family = v4 ? 4 : 6;
    memcpy(probe.ip4, ip4, 4);
    snprintf(probe.address, sizeof probe.address, "%s", ip);
    if (player_banned(&probe)) {
        *reason = "banned";
        return 1;
    }
    return 0;
}

static void _on_connect(void* user, conn_t* conn, uint32_t connect_data)
{
    server_conn_connect(user, conn, connect_data);
}

static void _on_receive(void* user, conn_t* conn, uint8_t channel, const uint8_t* data, size_t len)
{
    (void) channel; /* both channels carry game packets */
    if (conn_player(conn) == CONN_NO_PLAYER) {
        return; /* refused, or not a player yet */
    }
    server_conn_receive(user, conn, data, len);
}

static void _on_closed(void* user, conn_t* conn)
{
    server_conn_closed(user, conn);
    conn_set_player(conn, CONN_NO_PLAYER);
}

static int _on_in_use(void* user, const conn_t* conn)
{
    return server_conn_in_use(user, conn);
}

/* ---- lifecycle ---- */

void online_start(server_t* server)
{
    online.server = server;
    online.tokens = 1;
    /* settings, as the two modules read them before: config.toml, then the environment */
    int  webrtc_enabled = 0, master_enabled = 1;
    long webrtc_port = 0;
    char stun[1024], turn[1024] = "", turns[1024] = "", turn_user[128] = "", turn_cred[128] = "";
    char url[256] = "", country[8] = "", key_file[1100], cert_file[1100];
    snprintf(stun, sizeof stun, "stun:stun.l.google.com:19302");
    data_path(key_file, sizeof key_file, MASTER_KEY_FILE);
    data_path(cert_file, sizeof cert_file, WEBRTC_CERT_FILE);
    FILE* fp = fopen(server_config_path(), "r");
    if (fp != NULL) {
        char          err[200];
        toml_table_t* root = toml_parse_file(fp, err, sizeof err);
        fclose(fp);
        toml_table_t* t = root != NULL ? toml_table_in(root, "webrtc") : NULL;
        if (t != NULL) {
            toml_datum_t d = toml_int_in(t, "port");
            if (d.ok && d.u.i > 0) {
                webrtc_port = (long) d.u.i;
            }
            d = toml_bool_in(t, "enabled");
            if (d.ok) {
                webrtc_enabled = d.u.b;
            }
            _on_ice_key(t, "stun", stun, sizeof stun);
            _on_ice_key(t, "turn", turn, sizeof turn);
            _on_ice_key(t, "turns", turns, sizeof turns);
            d = toml_string_in(t, "turn_username");
            if (d.ok) {
                snprintf(turn_user, sizeof turn_user, "%s", d.u.s);
                free(d.u.s);
            }
            d = toml_string_in(t, "turn_credential");
            if (d.ok) {
                snprintf(turn_cred, sizeof turn_cred, "%s", d.u.s);
                free(d.u.s);
            }
        }
        t = root != NULL ? toml_table_in(root, "master") : NULL;
        if (t != NULL) {
            toml_datum_t d = toml_bool_in(t, "enabled");
            if (d.ok) {
                master_enabled = d.u.b;
            }
            d = toml_string_in(t, "url");
            if (d.ok) {
                snprintf(url, sizeof url, "%s", d.u.s);
                free(d.u.s);
            }
            d = toml_string_in(t, "key_file");
            if (d.ok) {
                /* relative to the data folder (--data), as the default is:
                   from the root, two profiles or the macOS app shared one key */
                if (d.u.s[0] == '/') {
                    snprintf(key_file, sizeof key_file, "%s", d.u.s);
                } else {
                    data_path(key_file, sizeof key_file, d.u.s);
                }
                free(d.u.s);
            }
            d = toml_bool_in(t, "connect_tokens");
            if (d.ok) {
                online.tokens = d.u.b;
            }
            d = toml_string_in(t, "country");
            if (d.ok) {
                snprintf(country, sizeof country, "%s", d.u.s);
                free(d.u.s);
            }
        }
        if (root != NULL) {
            toml_free(root);
        }
    }
    const char* env = getenv("SP_WEBRTC_ENABLED");
    if (env != NULL && *env != '\0') {
        webrtc_enabled = atoi(env) != 0;
    }
    env = getenv("SP_WEBRTC_PORT");
    if (env != NULL && *env != '\0') {
        webrtc_port = strtol(env, NULL, 10);
    }
    _on_env_copy("SP_WEBRTC_STUN", stun, sizeof stun);
    _on_env_copy("SP_WEBRTC_TURN", turn, sizeof turn);
    _on_env_copy("SP_WEBRTC_TURNS", turns, sizeof turns);
    _on_env_copy("SP_WEBRTC_TURN_USERNAME", turn_user, sizeof turn_user);
    _on_env_copy("SP_WEBRTC_TURN_CREDENTIAL", turn_cred, sizeof turn_cred);
    env = getenv("SP_MASTER_URL");
    if (env != NULL && *env != '\0') {
        snprintf(url, sizeof url, "%s", env);
        master_enabled = 1;
    }
    env = getenv("SP_MASTER_KEY");
    if (env != NULL && *env != '\0') {
        snprintf(key_file, sizeof key_file, "%s", env);
    }
    env = getenv("SP_CONNECT_TOKENS");
    if (env != NULL && *env != '\0') {
        online.tokens = !strcmp(env, "all") ? 2 : atoi(env) != 0;
    }
    env = getenv("SP_MASTER");
    if (env != NULL && !strcmp(env, "0")) {
        master_enabled = 0;
    }

    /* WebRTC is the players' own matches' (a join code: the friend's
       client, or a browser, comes through the match's room on Atyha's public
       relays); a dedicated server opens it too when its config says so, and
       browsers then join it by WebRTC direct from the master's list */
    int webrtc_on = webrtc_enabled || server->join_code[0];
    if (!webrtc_on) {
        LOG_INFO("WebRTC: off (a join code turns it on; [webrtc] enabled for a dedicated server)");
    } else if (webrtc_port < 0 || webrtc_port > 65535) {
        LOG_WARNING("webrtc: port %ld is not a port: no browser can join", webrtc_port);
        webrtc_on = 0;
    }

    /* a listen server (a player's own match with its bots, started from
       the menu) stays off the public list unless its host asked for it
       (--public): every singleplayer match was listed, and anyone could
       join it. A join code changes nothing here: its friends come through
       the match's room, never the master */
    int master_on = 1;
    if (server->join_code[0] && profile_is_075()) {
        LOG_WARNING("room: the join code is the 1.0 profile's (a 0.75 profile join needs a forwarded port)");
    }
    if (server->listen_private) {
        LOG_INFO("master: not listed (a listen server; --public lists it)");
        master_on = 0;
    } else if (!master_enabled || url[0] == '\0') {
        LOG_INFO("master: not listed (%s)", master_enabled ? "no [master] url" : "[master] enabled = false");
        master_on = 0;
    } else if (strncmp(url, "https://", 8) != 0 && strncmp(url, "http://", 7) != 0) {
        LOG_WARNING("master: url %s is not http(s)://: not listed", url);
        master_on = 0;
    }
    if (!webrtc_on && !master_on) {
        online.tokens = 0;
        return;
    }

    ngnet_set_log(_on_log);
    ngnet_set_event(_on_event);
    ngnet_set("webrtc", webrtc_on ? "1" : "0");
    if (webrtc_on && webrtc_port > 0) {
        char port[16];
        snprintf(port, sizeof port, "%ld", webrtc_port);
        ngnet_set("webrtc_port", port);
    }
    /* STUN first, then the TURN servers: the order the browser's row has */
    char relays[2200] = "";
    _on_ice_list_add(relays, sizeof relays, "turn", turn);
    _on_ice_list_add(relays, sizeof relays, "turns", turns);
    if (webrtc_on && relays[0] && !turn_user[0]) {
        LOG_WARNING("webrtc: TURN without turn_username / turn_credential: most relays refuse it");
    }
    ngnet_set("stun", stun);
    ngnet_set("turn", relays);
    ngnet_set("turn_username", turn_user);
    ngnet_set("turn_credential", turn_cred);
    /* the identity: the same files as before, so the master's row id and the
       DTLS fingerprint do not change */
    ngnet_set("key_file", key_file);
    ngnet_set("cert_file", cert_file);
    ngnet_set("master", master_on ? url : "-");
    if (country[0]) {
        ngnet_set("country", country);
    }
    /* a listen server whose host ticked "friends join by code" (--join-code):
       ngnet opens the match's room under it on Atyha's public relays, with the
       room's password (SP_JOIN_PASSWORD, from the host's client: never on the
       command line), and logs "Room <code> open" once a relay confirmed it
       (the host's client reads that line). A 0.75 profile server joins the
       ENet way and opens no room */
    if (server->join_code[0] && !profile_is_075()) {
        const char* password = getenv("SP_JOIN_PASSWORD");
        ngnet_set("join_code", server->join_code);
        ngnet_set("join_password", password != NULL ? password : "");
        ngnet_set("room_app", "ngspades");
    }
    if (server->listen_private) {
        ngnet_set("unlisted", "1");
    }
    _on_publish(server, 1);

    ngnet_server_events_t events = {
        .user    = server,
        .offer   = _on_offer,
        .connect = _on_connect,
        .receive = _on_receive,
        .closed  = _on_closed,
        .in_use  = _on_in_use,
    };
    if (ngnet_server_start(server->port, &events) != 0) {
        LOG_WARNING("net: the internet side did not start: no browsers, not listed");
        return;
    }
    online.running = 1;
}

void online_tick(server_t* server)
{
    if (!online.running) {
        return;
    }
    if (server->map_name[0] != '\0') { /* nothing to list between maps */
        _on_publish(server, 0);
    }
    ngnet_service();
}

void online_stop(void)
{
    if (!online.running) {
        return;
    }
    ngnet_server_stop();
    online.running = 0;
}

/* ---- connect tokens (the master's tokens.go) ----
 *
 * A 1.0 player from the internet joins only with a token from our master,
 * sent as its ClientCertificate: certificate "SADT" | 1 | server key (32) |
 * expiry u64 LE (unix s) | nonce length u8 | nonce, signed Ed25519 by the
 * master. It names this server and the nonce of this connection's Greeting,
 * so a flood of joins has to ask the master, one per connection, under its
 * per address limit. ngnet checks the certificate (ngnet_master_token_check);
 * when to ask for one is the game's policy. Not asked: a local address (the
 * LAN, the listen server's own player), a WebRTC connection (its offer came
 * through the master already), and while this server has not heard the
 * master's key in MASTER_TOKEN_TRUST_S: a master that is down must not lock
 * everyone out. */

static int _on_address_local(const char* address)
{
    unsigned char a[16];
    if (inet_pton(AF_INET, address, a) == 1) {
        return a[0] == 10 || a[0] == 127 || (a[0] == 172 && (a[1] & 0xF0) == 16) || (a[0] == 192 && a[1] == 168) ||
               (a[0] == 169 && a[1] == 254);
    }
    if (inet_pton(AF_INET6, address, a) == 1) {
        static const unsigned char loopback[16] = {[15] = 1};
        return !memcmp(a, loopback, 16) || (a[0] & 0xFE) == 0xFC || (a[0] == 0xFE && (a[1] & 0xC0) == 0x80);
    }
    return 0;
}

const char* master_token_needed(const conn_t* conn)
{
    if (!online.running || !online.tokens || conn == NULL) {
        return NULL;
    }
    if (!ngnet_master_listed() || !ngnet_master_token_trusted(MASTER_TOKEN_TRUST_S)) {
        return NULL;
    }
    if (strcmp(conn->transport->name, "enet") != 0) {
        return NULL;
    }
    if (online.tokens < 2 && _on_address_local(conn->address)) {
        return NULL;
    }
    return "internet";
}

int master_token_check(const uint8_t* nonce,
                       size_t         nonce_len,
                       const uint8_t* cert,
                       size_t         cert_len,
                       const uint8_t* sig,
                       size_t         sig_len,
                       const char**   why)
{
    return ngnet_master_token_check(nonce, nonce_len, cert, cert_len, sig, sig_len, why);
}
