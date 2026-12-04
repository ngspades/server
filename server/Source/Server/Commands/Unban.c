/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#include <Server/Net/Conn.h>
#include <Server/ParseConvert.h>
#include <Server/Player.h>
#include <Server/Server.h>
#include <Util/DataDir.h>
#include <Util/Log.h>
#include <Util/Notice.h>
#include <json-c/json_object.h>
#include <json-c/json_util.h>
#include <string.h>

#define BAD_ADDRESS "Incorrect amount of arguments or invalid IP"
#define NO_ADDRESS  "0.0.0.0"
#define TEXT_CAP    64

/* Canonical ban-list spelling of an address argument: IPv6 collapses to its
   /64 prefix, IPv4 is re-printed from the parsed octets. 0 if it is neither. */
static int ban_address_text(char* text, char* out, size_t size)
{
    ip_t v4;
    if (conn_ipv6_prefix(text, out, size)) {
        return 1;
    }
    int ok = parse_ip(text, &v4, NULL);
    if (ok) {
        format_ip_to_str(out, v4);
    }
    return ok;
}

static void write_back(struct json_object* root)
{
    json_object_to_file(data_bans_file(), root);
}

/* Reads a string field of a ban entry. Absent or non-string fields yield the
   fallback; a warning is logged for them unless the field is allowed to be
   missing. */
static const char* text_field(struct json_object* entry, const char* key, const char* fallback, int may_be_absent)
{
    struct json_object* value = NULL;
    int present = json_object_object_get_ex(entry, key, &value) && json_object_is_type(value, json_type_string);
    if (present) {
        return json_object_get_string(value);
    }
    if (!may_be_absent) {
        LOG_WARNING("Ban list entry has no \"%s\", using %s", key, fallback);
    }
    return fallback;
}

/* selector deciding whether a ban entry is the one being lifted */
typedef int (*selector_t)(struct json_object* entry, const char* a, const char* b);

/* Deletes all entries chosen by `select`, persisting after every deletion,
   and returns the number deleted. */
static int purge(struct json_object* root, struct json_object* bans, selector_t select, const char* a, const char* b)
{
    int deleted = 0;
    /* front to back; a deletion pulls the next entry into the same slot, so
       the slot is only advanced past entries that stay */
    size_t slot = 0;
    while (slot < json_object_array_length(bans)) {
        if (select(json_object_array_get_idx(bans, slot), a, b)) {
            json_object_array_del_idx(bans, slot, 1);
            write_back(root);
            deleted++;
            continue;
        }
        slot++;
    }
    return deleted;
}

static int select_by_ip(struct json_object* entry, const char* address, const char* unused)
{
    (void) unused;
    return !strcmp(text_field(entry, "IP", NO_ADDRESS, 1), address);
}

static int select_by_range(struct json_object* entry, const char* first, const char* last)
{
    if (strcmp(text_field(entry, "start_of_range", NO_ADDRESS, 0), first) != 0) {
        return 0;
    }
    return strcmp(text_field(entry, "end_of_range", NO_ADDRESS, 0), last) == 0;
}

/* /unban <ip> */
void cmd_unban(void* p_server, command_args_t arguments)
{
    (void) p_server;
    char canonical[TEXT_CAP];

    if (arguments.argc != 2 || !ban_address_text(arguments.argv[1], canonical, sizeof canonical)) {
        send_server_notice(arguments.player, arguments.console, BAD_ADDRESS);
        return;
    }
    struct json_object* list = NULL;
    struct json_object* doc  = bans_open(&list);

    const char* fmt = purge(doc, list, select_by_ip, canonical, NULL) > 0 ? "IP %s unbanned"
                                                                          : "IP %s not found in banned IP list";
    send_server_notice(arguments.player, arguments.console, fmt, canonical);
    json_object_put(doc);
}

/* /unbanrange <ip> <ip> */
void cmd_unban_range(void* p_server, command_args_t arguments)
{
    (void) p_server;
    ip_t  lo;
    ip_t  hi;
    char* rest = NULL;

    /* both addresses sit in one argument; the second parse starts at the
       separator left over by the first */
    int parsed = arguments.argc == 2 && parse_ip(arguments.argv[1], &lo, &rest) && parse_ip(rest, &hi, NULL);
    if (!parsed) {
        send_server_notice(arguments.player, arguments.console, BAD_ADDRESS);
        return;
    }
    char lo_text[TEXT_CAP];
    char hi_text[TEXT_CAP];
    format_ip_to_str(lo_text, lo);
    format_ip_to_str(hi_text, hi);

    struct json_object* list = NULL;
    struct json_object* doc  = bans_open(&list);

    int hits = purge(doc, list, select_by_range, lo_text, hi_text);
    send_server_notice(arguments.player,
                       arguments.console,
                       hits > 0 ? "IP range %s-%s unbanned" : "IP range %s-%s not found in banned IP ranges",
                       lo_text,
                       hi_text);
    json_object_put(doc);
}

/* /undoban: remove the most recent ban */
void cmd_undo_ban(void* p_server, command_args_t arguments)
{
    (void) p_server;
    if (arguments.argc != 1) {
        send_server_notice(arguments.player, arguments.console, "Too many arguments given to command");
        return;
    }
    struct json_object* list = NULL;
    struct json_object* doc  = bans_open(&list);
    size_t              size = json_object_array_length(list);

    if (size > 0) {
        size_t              newest = size - 1;
        struct json_object* entry  = json_object_array_get_idx(list, newest);
        const char*         single = text_field(entry, "IP", NO_ADDRESS, 1);
        if (single[0] == '0') {
            /* no single address, so it was a range */
            const char* lo = text_field(entry, "start_of_range", NO_ADDRESS, 0);
            const char* hi = text_field(entry, "end_of_range", NO_ADDRESS, 0);
            send_server_notice(arguments.player, arguments.console, "IP range %s-%s unbanned", lo, hi);
        } else {
            send_server_notice(arguments.player, arguments.console, "IP %s unbanned", single);
        }
        json_object_array_del_idx(list, newest, 1);
        write_back(doc);
    } else {
        send_server_notice(arguments.player, arguments.console, "There is no ban to undo");
    }
    json_object_put(doc);
}
