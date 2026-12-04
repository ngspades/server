/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

/* Parsing and formatting helpers: cell conversion, IPv4 text and range tests,
 * command-argument numbers, team names, bit-field copies. */

#include <Server/ParseConvert.h>

#include <Server/Structs/ServerStruct.h>
#include <Util/Types.h>
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define SPECTATOR_TEAM_ID 255

void copyBits(uint32_t* dst, uint32_t src, uint32_t endPos, uint32_t startPos)
{
    const uint32_t span = endPos - startPos + 1;
    uint32_t       keep = 0xFFFFFFFFu;
    if (span < 32) {
        keep = (1u << span) - 1u;
    }
    keep <<= startPos;
    *dst = (src & keep) | (*dst & ~keep);
}

vector3i_t vec3f_to_vec3i(vector3f_t float_vec)
{
    vector3i_t cell;
    cell.x = (int) floorf(float_vec.x);
    cell.y = (int) floorf(float_vec.y);
    cell.z = (int) floorf(float_vec.z);
    return cell;
}

/* exchange the byte order of the four octets (host <-> network view) */
static void reverse_octets(ip_t* ip)
{
    for (int lo = 0, hi = 3; lo < hi; ++lo, --hi) {
        uint8_t keep = ip->ip[lo];
        ip->ip[lo]   = ip->ip[hi];
        ip->ip[hi]   = keep;
    }
}

void swapIPStruct(ip_t* ip)
{
    reverse_octets(ip);
}

uint8_t octets_in_range(ip_t start, ip_t end, ip_t host)
{
    ip_t* all[3] = {&start, &end, &host};
    for (int k = 0; k < 3; ++k) {
        reverse_octets(all[k]);
    }
    if (host.ip32 < start.ip32) {
        return 0;
    }
    return host.ip32 <= end.ip32;
}

/* is `host` in the subnet that `banned` names through its prefix length */
static uint8_t in_cidr_block(ip_t host, ip_t banned)
{
    const uint32_t variable_part = 0xFFFFFFFFu >> banned.cidr;
    ip_t           low, high;

    banned.cidr = 0;
    reverse_octets(&banned);
    low  = banned;
    high = banned;
    low.ip32 &= ~variable_part;
    high.ip32 |= variable_part;
    reverse_octets(&low);
    reverse_octets(&high);
    return octets_in_range(low, high, host);
}

uint8_t ip_in_range(ip_t host, ip_t banned, ip_t startOfRange, ip_t endOfRange)
{
    const int is_subnet = banned.cidr > 0 && banned.cidr < 32;
    if (is_subnet) {
        return in_cidr_block(host, banned);
    }
    return octets_in_range(startOfRange, endOfRange, host) || host.ip32 == banned.ip32;
}

uint8_t format_str_to_ip(char* src, ip_t* dst)
{
    static const char* const with_prefix = "%hhu.%hhu.%hhu.%hhu/%hhu";
    static const char* const plain       = "%hhu.%hhu.%hhu.%hhu";

    if (sscanf(src, with_prefix, &dst->ip[0], &dst->ip[1], &dst->ip[2], &dst->ip[3], &dst->cidr) != 5) {
        dst->cidr = 0;
        return sscanf(src, plain, &dst->ip[0], &dst->ip[1], &dst->ip[2], &dst->ip[3]) == 4;
    }
    return 1;
}

void format_ip_to_str(char* dst, ip_t src)
{
    if (src.cidr == 0) {
        snprintf(dst, 16, "%d.%d.%d.%d", src.ip[0], src.ip[1], src.ip[2], src.ip[3]);
        return;
    }
    snprintf(dst, 19, "%d.%d.%d.%d/%d", src.ip[0], src.ip[1], src.ip[2], src.ip[3], src.cidr);
}

void team_id_to_str(server_t* server, char* dst, int team)
{
    if (team != SPECTATOR_TEAM_ID) {
        snprintf(dst, 11, "%s", server->protocol.name_team[team]);
        return;
    }
    snprintf(dst, 15, "%s", "Spectator Team");
}

uint8_t parse_byte(char* s, uint8_t* byte, char** end)
{
    char*    stop  = NULL;
    intmax_t value = strtoimax(s, &stop, 10);
    int      good  = stop != s && value >= 0 && value <= 255;

    if (good) {
        *byte = (uint8_t) value;
        if (end != NULL) {
            *end = stop;
        }
    }
    return good ? 1 : 0;
}

uint8_t parse_float(char* s, float* value, char** end)
{
    char*  stop   = NULL;
    double parsed = strtod(s, &stop);

    if (stop == s) {
        return 0;
    }
    if (end != NULL) {
        *end = stop;
    }
    *value = (float) parsed;
    return 1;
}

/* a player is named as "#<id>"; there is no lookup by name */
uint8_t parse_player(char* s, uint8_t* player_id, char** end)
{
    if (s[0] == '#' && s[1] != '\0') {
        return parse_byte(s + 1, player_id, end);
    }
    return 0;
}

uint8_t parse_ip(char* s, ip_t* ip, char** end)
{
    char* cursor = s;

    for (int octet = 0; octet < 4; octet++) {
        if (octet > 0) {
            if (*cursor != '.') {
                return 0;
            }
            cursor++;
        }
        if (!parse_byte(cursor, &ip->ip[octet], &cursor)) {
            return 0;
        }
    }

    uint8_t prefix = 0;
    if (*cursor == '/' && (!parse_byte(cursor + 1, &prefix, &cursor) || prefix > 32)) {
        return 0;
    }
    ip->cidr = prefix;
    if (end != NULL) {
        *end = cursor;
    }
    return 1;
}
