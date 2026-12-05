/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

#include <Server/Audit.h>
#include <Server/Commands/CommandManager.h>
#include <Server/Commands/Commands.h>
#include <Server/HostPackets.h>
#include <Server/Net/Conn.h>
#include <Server/Packets/Packets.h>
#include <Server/ParseConvert.h>
#include <Server/Player.h>
#include <Server/Plugins.h>
#include <Server/Server.h>
#include <Server/Structs/ServerStruct.h>
#include <Util/Alloc.h>
#include <Util/DataDir.h>
#include <Util/Enums.h>
#include <Util/JSONHelpers.h>
#include <Util/Log.h>
#include <Util/Notice.h>
#include <Util/Types.h>
#include <ctype.h>
#include <enet/enet.h>
#include <json-c/json.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <uthash/uthash.h>
#include <uthash/utlist.h>

/* longest input line a command may be, in characters */
enum
{
    COMMAND_LINE_MAX = 1000
};

#define MAX_ARGUMENTS ((uint32_t) (sizeof(((command_args_t*) 0)->argv) / sizeof(char*)))

uint8_t player_has_permission(server_t* server, player_t* player, uint8_t console, uint32_t permission)
{
    if (console) {
        return permission;
    }
    if (player == NULL) {
        return 0;
    }
    /* whoever hosts a listen server needs no /login */
    if (server != NULL && server->listen_mode && player_is_host(server, player)) {
        return 1;
    }
    return permission & player->permissions;
}

/* ---- registry ---- */

void command_create(server_t* server,
                    uint8_t   parse_args,
                    void (*command)(void* server, command_args_t arguments),
                    char     id[30],
                    char     description[1024],
                    uint32_t permissions)
{
    command_t* entry = ng_malloc(sizeof(command_t));
    entry->execute      = command;
    entry->parse_args   = parse_args;
    entry->permissions  = permissions;
    entry->next         = NULL;
    snprintf(entry->description, sizeof entry->description, "%s", description);
    snprintf(entry->id, sizeof entry->id, "%s", id);
    HASH_ADD_STR(server->cmds_map, id, entry);
    LL_APPEND(server->cmds_list, entry);
}

void command_free(server_t* server, command_t* command)
{
    HASH_DEL(server->cmds_map, command);
    LL_DELETE(server->cmds_list, command);
    free(command);
}

void free_all_commands(server_t* server)
{
    command_t *entry, *tmp;
    HASH_ITER(hh, server->cmds_map, entry, tmp)
    {
        command_free(server, entry);
    }
}

/* the built-in commands; the columns are command_manager_t's */
static command_manager_t builtin_commands[] = {
    {"/addbot", 1, cmd_addbot, 0, "Adds bots to the server. Usage: addbot [n] [blue|green]"},
    {"/admin", 0, cmd_admin, 0, "Sends a message to all online admins."},
    {"/adminmute", 1, cmd_admin_mute, 30, "Mutes or unmutes player from /admin usage"},
    {"/autofill", 1, cmd_autofill, 0, "Keeps the given player count as bots. Usage: autofill <n>"},
    {"/ban", 0, cmd_ban_custom, 30, "Puts specified IP into ban list"},
    {"/banrange", 0, cmd_ban_range, 30, "Bans specified IP range"},
    {"/botfill", 1, cmd_botfill, 0, "Tops both teams up to n players each. Usage: botfill <n>"},
    {"/bots", 0, cmd_bots, 0, "Shows bot, human and autofill counts"},
    {"/client", 1, cmd_clin, 0, "Shows players client info"},
    {"/clin", 1, cmd_clin, 0, "Shows players client info"},
    {"/classes", 1, cmd_classes, 30, "Turns the classes on or off (the zombie mode's). Usage: classes [on|off]"},
    {"/dban", 0, cmd_ban_custom, 30, "Bans specified player for a day"},
    {"/hban", 0, cmd_ban_custom, 30, "Bans specified player for 6 hours"},
    {"/help", 0, cmd_help, 0, "Shows commands and their description"},
    {"/intel", 0, cmd_intel, 0, "Shows info about intel"},
    {"/inv", 0, cmd_inv, 30, "Makes you go invisible"},
    {"/kick", 1, cmd_kick, 30, "Kicks specified player from the server"},
    {"/kickbot", 1, cmd_kickbot, 0, "Removes the bot with the given id. Usage: kickbot <id>"},
    {"/kickbots", 0, cmd_kickbots, 0, "Removes every bot from the server"},
    {"/colinfo", 1, cmd_colinfo, 0, "debug: dump a map column"},
    {"/kill", 1, cmd_kill, 0, "Kills player who sent it or player specified in argument"},
    {"/login", 1, cmd_login, 0, "Login command. First argument is a role. Second password"},
    {"/logout", 0, cmd_logout, 31, "Logs out logged in player"},
    {"/mban", 0, cmd_ban_custom, 30, "Bans specified player for a month"},
    {"/mute", 1, cmd_mute, 30, "Mutes or unmutes specified player"},
    {"/pban", 0, cmd_ban_custom, 30, "Permanently bans a specified player"},
    {"/pm", 0, cmd_pm, 0, "Private message to specified player"},
    {"/profile", 0, cmd_profile, 30, "Shows the server's profile (1.0 or 0.75), config, data folder, ports and masters"},
    {"/ratio", 1, cmd_ratio, 0, "Shows yours or requested player ratio"},
    {"/reset", 0, cmd_reset, 24, "Resets server and loads next map"},
    {"/say", 0, cmd_say, 30, "Send message to everyone as the server"},
    {"/server", 0, cmd_server, 0, "Shows info about the server"},
    {"/score", 0, cmd_score, 0, "Shows the teams' score and the match limit"},
    {"/stats", 0, cmd_stats, 0, "Shows your match stats, or a player's. Usage: stats [player]"},
    {"/time", 0, cmd_time, 0, "Shows how long this match has been running"},
    {"/nextmap", 0, cmd_nextmap, 24, "Loads the next map of the rotation"},
    {"/crate", 1, cmd_crate, 24, "Drops a supply crate on a player (yourself without one). Usage: crate <ammo|health> [player]"},
    {"/night", 1, cmd_night, 24, "Night or day for the 0.75 clients (Daytime and Weather). Usage: night [on|off]"},
    {"/sky", 1, cmd_sky, 24, "The time of day and the weather (1.0). Usage: sky [time <hh:mm|day|night|dawn|dusk> | rate <n> | weather <kind> [0..100] | moon <0..100>]"},
    {"/outfit", 1, cmd_outfit, 24, "How a player or a team looks (1.0). Usage: outfit <player> <0..255> [colour] | outfit team <1|2> <0..254>"},
    {"/perk", 1, cmd_perk, 30, "Grants a perk for a test. Usage: perk <mg|sentry|jetpack|landmine|dynamite> [player]"},
    {"/endmatch", 0, cmd_endmatch, 24, "Ends the match now (the summary, then the next map). Usage: endmatch [1|2]: that team wins"},
    {"/map", 1, cmd_map, 24, "Loads a map now. Usage: map <Name>"},
    {"/restart", 0, cmd_restart, 24, "Reloads the current map"},
    {"/extend", 1, cmd_extend, 24, "Adds minutes to a timed match. Usage: extend <minutes>"},
    {"/tb", 1, cmd_toggle_build, 30, "Toggles ability to build for everyone or specified player"},
    {"/tk", 1, cmd_toggle_kill, 30, "Toggles ability to kill for everyone or specified player"},
    {"/tp", 1, cmd_tp, 24, "Teleports specified player to another specified player"},
    {"/tpc", 1, cmd_tpc, 24, "Teleports to specified cordinates"},
    {"/ttk", 1, cmd_toggle_team_kill, 30, "Toggles ability to team kill for everyone or specified player"},
    {"/unban", 0, cmd_unban, 30, "Unbans specified IP"},
    {"/unbanrange", 0, cmd_unban_range, 30, "Unbans specified IP range"},
    {"/undoban", 0, cmd_undo_ban, 30, "Reverts the last ban"},
    {"/ups", 1, cmd_ups, 0, "Sets UPS of player to requested ammount. Range: 1-300"},
    {"/wban", 0, cmd_ban_custom, 30, "Bans specified player for a week"},
    {"/shutdown", 0, cmd_shutdown, 16, "Shutdown the server"},
};

/* /help prints the list in this order: by id, the leading '/' included */
static int compare_by_id(command_t* a, command_t* b)
{
    return strcmp(a->id, b->id);
}

void command_populate_all(server_t* server)
{
    server->cmds_list = NULL;
    for (size_t i = 0; i < sizeof builtin_commands / sizeof builtin_commands[0]; ++i) {
        command_manager_t* row = &builtin_commands[i];
        command_create(server, row->parse_args, row->command, row->id, row->description, row->permissions);
    }
    LL_SORT(server->cmds_list, compare_by_id);
}

/* ---- tokenising ---- */

static int is_blank(char c)
{
    return c == ' ' || c == '\t';
}

static void add_argument(command_args_t* arguments, const char* text, size_t length)
{
    char* copy = ng_malloc(length + 1);
    memcpy(copy, text, length);
    copy[length] = '\0';
    arguments->argv[arguments->argc++] = copy;
}

static void parse_failed(command_args_t* arguments, const char* why)
{
    send_server_notice(arguments->player, arguments->console, "Failed to parse the command: %s", why);
}

/* Splits the line after the command word into arguments: blank separated,
   with "double quotes" holding blanks; a backslash keeps the next character
   from ending an argument and stays in the text. 1 on success, 0 after
   telling the user what is wrong with the line. */
static int split_arguments(command_args_t* arguments, const char* line, size_t from)
{
    size_t i = from;

    while (arguments->argc < MAX_ARGUMENTS) {
        while (is_blank(line[i])) {
            i++;
        }
        if (line[i] == '\0') {
            break;
        }
        int quoted = line[i] == '"';
        if (quoted) {
            i++;
        }
        size_t begin = i;
        int    closed = 0;
        while (line[i] != '\0') {
            char c = line[i];
            if (c == '\\') {
                i += line[i + 1] != '\0' ? 2 : 1;
                continue;
            }
            if (c == '"') {
                if (!quoted) {
                    parse_failed(arguments, "found a stray \" symbol");
                    return 0;
                }
                closed = 1;
                break;
            }
            if (!quoted && is_blank(c)) {
                break;
            }
            i++;
        }
        if (quoted && !closed) {
            parse_failed(arguments, "missing a \" symbol");
            return 0;
        }
        size_t length = i - begin;
        if (closed) {
            i++; /* the closing quote must end the argument */
            if (line[i] != '\0' && !is_blank(line[i])) {
                parse_failed(arguments, "found more symbols after the \" symbol");
                return 0;
            }
        }
        if (length > 0) {
            add_argument(arguments, line + begin, length);
        }
    }
    return 1;
}

/* The whole text after the command word as one argument (the single blank
   after the word is dropped, any further ones are kept). */
static int take_rest(command_args_t* arguments, const char* line, size_t word_length)
{
    size_t total = strlen(line);
    if (total > word_length + 1) {
        add_argument(arguments, line + word_length + 1, total - word_length - 1);
    }
    return 1;
}

/* ---- dispatch ---- */

void command_handle(server_t* server, player_t* player, char* message, uint8_t console)
{
    if (strlen(message) > COMMAND_LINE_MAX) {
        send_server_notice(player,
                           console,
                           "This command is longer then the 1000 character limit. Thus it has been ignored");
        return;
    }

    /* the command word, in lower case after its '/'; the arguments keep theirs */
    char   word[COMMAND_LINE_MAX + 1];
    size_t word_length = 0;
    while (message[word_length] != '\0' && !isspace((unsigned char) message[word_length])) {
        if (word_length > 0) {
            message[word_length] = (char) tolower((unsigned char) message[word_length]);
        }
        word[word_length] = message[word_length];
        word_length++;
    }
    word[word_length] = '\0';

    command_t* cmd = NULL;
    HASH_FIND_STR(server->cmds_map, word, cmd);
    if (cmd == NULL) {
        plugins_on_command(server, player, console, message);
        return;
    }

    command_args_t arguments;
    memset(&arguments, 0, sizeof arguments);
    arguments.player      = player;
    arguments.server      = server;
    arguments.console     = console;
    arguments.permissions = cmd->permissions;
    arguments.argc        = 1;
    arguments.argv[0]     = word;

    int parsed = cmd->parse_args ? split_arguments(&arguments, message, word_length)
                                 : take_rest(&arguments, message, word_length);
    if (parsed) {
        if (cmd->permissions == 0 || player_has_permission(server, player, console, cmd->permissions) > 0) {
            audit_command(player, console, word, (int) arguments.argc);
            cmd->execute(server, arguments);
        } else {
            send_server_notice(player, console, "You do not have permissions to use this command");
        }
    }
    /* argv[0] is the stack copy; the rest were allocated */
    for (uint32_t i = 1; i < arguments.argc; ++i) {
        free(arguments.argv[i]);
    }
}

/* ---- bans ---- */

void cmd_generate_ban(server_t* server, command_args_t arguments, float time, ip_t ip, const char* ipv6, char* reason)
{
    char address[64];
    if (ipv6 != NULL) {
        snprintf(address, sizeof address, "%s", ipv6);
    } else {
        format_ip_to_str(address, ip);
    }

    struct json_object* bans;
    struct json_object* root = bans_open(&bans);

    /* whoever is connected from the address goes, and the first of them
       names the ban */
    const char* name = "Deuce";
    int         named = 0;
    player_t *  player, *tmp;
    HASH_ITER(hh, server->players, player, tmp)
    {
        if (player->state == STATE_DISCONNECTED || player->is_bot) {
            continue;
        }
        char        prefix[64];
        const char* prefix_text = conn_player_prefix(player, prefix, sizeof prefix);
        int         same        = ipv6 != NULL ? (prefix_text != NULL && strcmp(prefix_text, ipv6) == 0)
                                               : (prefix_text == NULL && player->ip.ip32 == ip.ip32);
        if (!same) {
            continue;
        }
        if (!named) {
            name  = player->name;
            named = 1;
        }
        notice_kick(player, REASON_BANNED, CONN_CLOSE, "You were banned from this server");
    }

    struct json_object* entry = json_object_new_object();
    json_object_object_add(entry, "Name", json_object_new_string(name));
    json_object_object_add(entry, "IP", json_object_new_string(address));
    json_object_object_add(entry, "Time", json_object_new_double(time));
    /* the reason follows the address after one blank */
    if (reason != NULL && reason[0] == ' ' && reason[1] != '\0') {
        json_object_object_add(entry, "Reason", json_object_new_string(reason + 1));
    }
    json_object_array_add(bans, entry);
    json_object_to_file(data_bans_file(), root);
    json_object_put(root);

    if (time == 0) {
        send_server_notice(arguments.player, arguments.console, "IP %s has been permanently banned", address);
    } else {
        send_server_notice(arguments.player,
                           arguments.console,
                           "IP %s has been banned for %f minutes",
                           address,
                           time);
    }
}
