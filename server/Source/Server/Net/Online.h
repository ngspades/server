// Copyright (c) 2026 ngspades contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef SERVER_NET_ONLINE_H
#define SERVER_NET_ONLINE_H

/*
 * The server's internet side, on ngnet (common/ngnet, https://github.com/ngspades/ngnet):
 * the browsers' WebRTC transport (docs/web.md phase 2, docs/protocol-1.0.md
 * "WebRTC transport") and the client of our master server (the server list,
 * the signed announce, the browsers' signalling, join codes). The library
 * carries bytes and talks to the master; what is the game's stays here:
 * the config.toml and SP_* settings that become ngnet_set calls, who may
 * join (bans, a full server), what the list shows, connect tokens.
 *
 * Settings, as before (config.toml; the SP_* environment wins):
 *   [webrtc] enabled port stun turn turns turn_username turn_credential
 *            SP_WEBRTC_ENABLED, _PORT, _STUN, _TURN, _TURNS, _TURN_USERNAME, _TURN_CREDENTIAL
 *   [master] enabled url country key_file connect_tokens
 *            SP_MASTER=0, SP_MASTER_URL (turns it on), SP_MASTER_KEY, SP_CONNECT_TOKENS
 * The server's identity stays the same: key_file defaults to <data>/master.key
 * (the master's row id) and the DTLS certificate is <data>/webrtc.pem.
 *
 * Events (EVT master ..., EVT webrtc ...) are the library's, through
 * ngnet_set_event: docs/protocol-1.0.md lists them.
 */

#include <Server/Net/Conn.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct server;

/* reads the settings above, tells ngnet and starts it: WebRTC for the
   browsers and the announce, each only when the config allows. The server
   still runs when either fails */
void online_start(struct server* server);
/* on the tick: what the list shows, then ngnet_service() (the offers, the
   announce, every event of a browser) */
void online_tick(struct server* server);
/* sends `leave` to the master (waits up to 3 s), disconnects the browsers */
void online_stop(void);

/* connect tokens: the reason a ClientCertificate must carry one from this
   connection ("internet"), NULL when it need not (tokens off, no key from
   the master lately, a local address, WebRTC) */
const char* master_token_needed(const conn_t* conn);
/* 1 when the certificate is the master's token for this server and this
   connection's Greeting nonce; else 0 and why (format, server, expired,
   nonce, signature) */
int master_token_check(const uint8_t* nonce,
                       size_t         nonce_len,
                       const uint8_t* cert,
                       size_t         cert_len,
                       const uint8_t* sig,
                       size_t         sig_len,
                       const char**   why);

#ifdef __cplusplus
}
#endif

#endif
