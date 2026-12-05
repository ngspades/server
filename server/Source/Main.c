/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */

/*
 * Entry point of the game server: picks the profile, finds the data root and
 * the data folder, makes sure a config exists, reads it together with the
 * command line and the environment, and hands a server_args to server_start.
 */

#include <Server/Bots.h>
#include <Server/Commands/CommandManager.h>
#include <Server/ConfigCheck.h>
#include <Server/ConfigKeys.h>
#include <Server/Gamemodes/Gamemode.h>
#include <Server/Legacy/Ext075.h>
#include <Server/Legacy/Master075.h>
#include <Server/Map.h>
#include <Server/MapDownload.h>
#include <Server/Plugins.h>
#include <Server/Profile.h>
#include <Server/Server.h>
#include <Server/Sky.h>
#include <Server/Structs/ServerStruct.h>
#include <Server/Structs/StartStruct.h>
#include <Util/Alloc.h>
#include <Util/DataDir.h>
#include <Util/Log.h>
#include <Util/TOMLHelpers.h>
#include <modes/modes.h>
#include <ngnet/p2p.h>
#include <server_default_configs.h>
#include <tomlc99/toml.h>
#include <uthash/utlist.h>

#include <errno.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#ifdef _WIN32
    #include <direct.h>
    #include <io.h>
    #define chdir_to(p)   _chdir(p)
    #define make_dir(p)   _mkdir(p)
    #define getcwd_to     _getcwd
#else
    #include <fcntl.h>
    #include <unistd.h>
    #define chdir_to(p)   chdir(p)
    #define make_dir(p)   mkdir((p), 0755)
    #define getcwd_to     getcwd
    #if defined(__has_include)
        #if __has_include(<execinfo.h>)
            #include <execinfo.h>
            #define MAIN_HAS_BACKTRACE 1
        #endif
    #endif
#endif

#define PROFILE_075_DATA_DIR "data-075"
#define CONFIG_10            "Resources/config.toml"
#define CONFIG_075           "Resources/config-075.toml"

static const char kNoText[] = "";
static const char kTomlMode[] = "toml";
static char       kGameToken[] = "{game}";
static char       kBlueName[]  = "Blue Team";
static char       kGreenName[] = "Green Team";

/* ------------------------------------------------------------------ */
/* Small helpers                                                       */
/* ------------------------------------------------------------------ */

/* The value after the first (or last) occurrence of flag that has one. */
static const char* flag_value(int argc, char** argv, const char* flag, int last)
{
    const char* found = NULL;
    for (int k = 1; k + 1 < argc; k++) {
        if (strcmp(argv[k], flag) == 0) {
            found = argv[k + 1];
            if (!last)
                break;
        }
    }
    return found;
}

static int has_flag(int argc, char** argv, const char* flag)
{
    for (int k = 1; k < argc; k++) {
        if (strcmp(argv[k], flag) == 0)
            return 1;
    }
    return 0;
}

static const char* env_text(const char* name)
{
    const char* v = getenv(name);
    return (v != NULL && v[0] != '\0') ? v : NULL;
}

/* A new string where every {game} is the game's server title. */
static char* expand_game_name(char* text, int owned)
{
    static const char token[] = "{game}";
    const size_t      tlen    = sizeof token - 1;
    const size_t      glen    = strlen(GAME_SERVER_TITLE);

    size_t hits = 0;
    for (const char* p = text; (p = strstr(p, token)) != NULL; p += tlen)
        hits++;

    char* out = ng_malloc(strlen(text) + hits * glen + 1);
    char* w   = out;
    for (const char* r = text; *r != '\0';) {
        if (strncmp(r, token, tlen) == 0) {
            memcpy(w, GAME_SERVER_TITLE, glen);
            w += glen;
            r += tlen;
        } else {
            *w++ = *r++;
        }
    }
    *w = '\0';
    if (owned)
        free(text);
    return out;
}

static void free_maps(string_node_t** list, int* count)
{
    string_node_t *it, *tmp;
    DL_FOREACH_SAFE(*list, it, tmp)
    {
        DL_DELETE(*list, it);
        free(it->string);
        free(it);
    }
    *count = 0;
}

static void append_map(string_node_t** list, int* count, const char* name)
{
    string_node_t* node = ng_malloc(sizeof *node);
    node->string        = strdup(name);
    node->next = node->prev = NULL;
    DL_APPEND(*list, node);
    (*count)++;
}

/* [key] of table as a map list; absent key: the list stays as it is. */
static void maps_from_table(toml_table_t* table, const char* key, string_node_t** list, int* count)
{
    toml_array_t* arr = toml_array_in(table, key);
    if (arr == NULL)
        return;
    free_maps(list, count);
    int n = toml_array_nelem(arr);
    for (int k = 0; k < n; k++) {
        toml_datum_t d = toml_string_at(arr, k);
        if (!d.ok)
            continue;
        append_map(list, count, d.u.s);
        free(d.u.s);
    }
}

static int profile_075_mode(const char* name)
{
    if (strcmp(name, "ctf") == 0 || strcmp(name, "tc") == 0 || strcmp(name, "babel") == 0)
        return 1;
    return plugins_exists(name);
}

/* ------------------------------------------------------------------ */
/* Where things live                                                   */
/* ------------------------------------------------------------------ */

static int file_exists(const char* path)
{
    struct stat st;
    return stat(path, &st) == 0;
}

/* --root, else the first of ., .., ../.. that holds a Resources config */
static const char* resolve_data_root(int argc, char** argv)
{
    static char root[512];
    const char* given = flag_value(argc, argv, "--root", 0);
    if (given != NULL) {
        snprintf(root, sizeof root, "%s", given);
        return root;
    }

    static const char* const bases[]   = {".", "..", "../.."};
    static const char* const configs[] = {CONFIG_10, CONFIG_075};
    for (size_t b = 0; b < sizeof bases / sizeof bases[0]; b++) {
        for (size_t c = 0; c < sizeof configs / sizeof configs[0]; c++) {
            char path[600];
            snprintf(path, sizeof path, "%s/%s", bases[b], configs[c]);
            if (file_exists(path)) {
                snprintf(root, sizeof root, "%s", bases[b]);
                return root;
            }
        }
    }
    return NULL;
}

static const char* resolve_data_dir(int argc, char** argv)
{
    const char* given = flag_value(argc, argv, "--data", 0);
    if (given != NULL)
        return given;
    given = env_text("SP_DATA_DIR");
    if (given != NULL)
        return given;
    return profile_is_075() ? PROFILE_075_DATA_DIR : NULL;
}

static void write_default_config(void)
{
    const char* path = server_config_path();
    const char* text;
    if (strcmp(path, CONFIG_10) == 0)
        text = default_config;
    else if (strcmp(path, CONFIG_075) == 0)
        text = default_config_075;
    else
        return;

    make_dir("Resources");
    FILE* f = fopen(path, "wb");
    if (f == NULL)
        return;
    size_t len = strlen(text);
    int    bad = fwrite(text, 1, len, f) != len;
    if (fclose(f) != 0)
        bad = 1;
    if (bad) {
        remove(path);
        return;
    }
    LOG_INFO("No %s here: wrote the default one (change its passwords and name)", path);
}

/* ------------------------------------------------------------------ */
/* Maps                                                                */
/* ------------------------------------------------------------------ */

/* Resolves names to folder names and fetches what is missing; drops the rest. */
static void install_rotation(string_node_t** list, int* count)
{
    string_node_t *it, *tmp;
    DL_FOREACH_SAFE(*list, it, tmp)
    {
        char folder[MAP_NAME_MAX + 1];
        if (map_resolve_alias(it->string, folder, sizeof folder, 1)) {
            char* copy = strdup(folder);
            if (copy != NULL) {
                free(it->string);
                it->string = copy;
            }
        }
        if (map_download_now(it->string))
            continue;
        LOG_WARNING("Map '%s' is not installed%s: left out of the rotation", it->string,
                    map_download_enabled() ? " and could not be downloaded" : " ([maps] download is off)");
        DL_DELETE(*list, it);
        free(it->string);
        free(it);
        (*count)--;
    }
}

static void warn_default_passwords(const char* manager, const char* admin, const char* moderator, const char* guard,
                                   const char* trusted)
{
    const char* const roles[5] = {"manager", "admin", "moderator", "guard", "trusted"};
    const char* const given[5] = {manager, admin, moderator, guard, trusted};
    static const char stars[]  = "****************************************************************";

    int bad = 0;
    for (int k = 0; k < 5; k++) {
        if (given[k] != NULL && strncmp(given[k], "changeme", 8) == 0)
            bad++;
    }
    if (bad == 0)
        return;

    LOG_WARNING("%s", stars);
    for (int k = 0; k < 5; k++) {
        if (given[k] != NULL && strncmp(given[k], "changeme", 8) == 0)
            LOG_WARNING("The %s password is still the default '%s': anyone can log in with it.", roles[k], given[k]);
    }
    LOG_WARNING("Change them in %s, [passwords], then restart the server.", server_config_path());
    LOG_WARNING("%s", stars);
}

/* ------------------------------------------------------------------ */
/* Help                                                                */
/* ------------------------------------------------------------------ */

static void print_help(void)
{
    printf("Usage: %s [options]\n\n", GAME_SERVER_BINARY);
    printf("  --profile <10|075>    protocol profile (also SP_PROFILE; default 10)\n");
    printf("  --config <path>       config file (default Resources/config.toml, or config-075.toml)\n");
    printf("  --root <dir>          folder that holds Resources/\n");
    printf("  --data <dir>          folder for logs and saved data (also SP_DATA_DIR)\n");
    printf("  --check-config        check the config file and exit\n");
    printf("  --port <n>            UDP port\n");
    printf("  --preset <name>       use [presets.<name>] of the config (also SP_PRESET)\n");
    printf("  --gamemode <name>     ctf, ngctf, babel, arena, zombie, creative or a Lua mode\n");
    printf("                        (0.75 profile: ctf or babel)\n");
    printf("  --map <Name>          play this map only\n");
    printf("  --maps-dir <dir>      folder with extra maps\n");
    printf("  --classes <0|1>       classes off or on\n");
    printf("  --first-infected <n>  zombie mode: first infected player (auto, or a number)\n");
    printf("  --bots <n>            bots at start\n");
    printf("  --team-bots <a> <b>   bots per team at start\n");
    printf("  --bots-test           one strong enemy bot\n");
    printf("  --listen              play in a private game of your own\n");
    printf("  --server              listen mode without the private flag\n");
    printf("  --public              make a listen game public\n");
    printf("  --help, -h            this text\n");
}

/* ------------------------------------------------------------------ */
/* Crash log                                                           */
/* ------------------------------------------------------------------ */

#ifdef MAIN_HAS_BACKTRACE
static char crash_log_path[1100] = "logs/crash.log";

static void put_number(char* out, size_t size, const char* prefix, long long v, const char* suffix)
{
    char   digits[24];
    int    n   = 0;
    size_t at  = 0;
    unsigned long long u = v < 0 ? 0 : (unsigned long long) v;
    do {
        digits[n++] = (char) ('0' + u % 10);
        u /= 10;
    } while (u > 0 && n < 22);
    for (const char* c = prefix; *c != '\0' && at + 1 < size; c++)
        out[at++] = *c;
    while (n > 0 && at + 1 < size)
        out[at++] = digits[--n];
    for (const char* c = suffix; *c != '\0' && at + 1 < size; c++)
        out[at++] = *c;
    out[at] = '\0';
}

static void on_crash(int sig)
{
    static volatile sig_atomic_t inside;
    if (inside)
        _exit(128 + sig);
    inside = 1;

    void* frames[64];
    int   n = backtrace(frames, 64);

    char head[96];
    put_number(head, sizeof head, "signal ", sig, " at ");
    size_t hl = strlen(head);
    put_number(head + hl, sizeof head - hl, "", (long long) time(NULL), "\n");

    int fd = open(crash_log_path, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd >= 0) {
        (void) !write(fd, head, strlen(head));
        backtrace_symbols_fd(frames, n, fd);
        close(fd);
    }

    char msg[1300];
    put_number(msg, sizeof msg, "signal ", sig, ": stack in ");
    size_t ml = strlen(msg);
    snprintf(msg + ml, sizeof msg - ml, "%s\n", crash_log_path);
    (void) !write(STDERR_FILENO, msg, strlen(msg));
    backtrace_symbols_fd(frames, n, STDERR_FILENO);

    signal(sig, SIG_DFL);
    raise(sig);
}
#endif

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

#ifdef SP_SWITCH_HOST
    #define main sd_server_main
#endif

int main(int argc, char** argv)
{
    for (int k = 1; k < argc; k++) {
        if (strcmp(argv[k], "--help") == 0 || strcmp(argv[k], "-h") == 0) {
            print_help();
            return 0;
        }
    }

    if (server_profile_parse(argc, argv) != 0)
        return 1;

    const char* data_root = resolve_data_root(argc, argv);
    if (data_root != NULL && chdir_to(data_root) != 0) {
        fprintf(stderr, "Cannot enter data root '%s'\n", data_root);
        return 1;
    }

    const char* want_data = resolve_data_dir(argc, argv);
    if (data_dir_set(want_data) != 0) {
        fprintf(stderr, "Cannot use the data folder '%s'\n", want_data != NULL ? want_data : "");
        return 1;
    }
    if (*data_dir() != '\0')
        LOG_INFO("Data folder: %s", data_dir());

#ifndef _WIN32
    {
        char logs[1100];
        mkdir(data_path(logs, sizeof logs, "logs"), 0755);
    #ifdef MAIN_HAS_BACKTRACE
        data_path(crash_log_path, sizeof crash_log_path, "logs/crash.log");
        signal(SIGSEGV, on_crash);
        signal(SIGABRT, on_crash);
        signal(SIGBUS, on_crash);
    #endif
    }
#endif

    const char* config = server_config_path();
    if (!file_exists(config) && data_root != NULL) {
        write_default_config();
    }
    if (!file_exists(config)) {
        char here[512];
        if (getcwd_to(here, sizeof here) == NULL)
            snprintf(here, sizeof here, ".");
        fprintf(stderr, "Config file '%s' not found (data root %s)\n", config, here);
        if (strcmp(config, CONFIG_075) == 0) {
            fprintf(stderr, "The 0.75 profile reads its own config, not the 1.0 one.\n");
            fprintf(stderr, "Create it with: cp Resources/config.toml Resources/config-075.toml (and change the port)\n");
        } else if (strcmp(config, CONFIG_10) == 0) {
            fprintf(stderr, "Start the server from its folder, or give it --root <dir> (the folder holding Resources/)\n");
        }
        return 1;
    }

    if (has_flag(argc, argv, "--check-config")) {
        char errors[8192];
        errors[0] = '\0';
        int bad   = config_check(config, errors, sizeof errors);
        if (errors[0] != '\0')
            fputs(errors, bad > 0 ? stderr : stdout);
        if (bad == 0)
            printf("%s: no errors\n", config);
        return bad == 0 ? 0 : 1;
    }

    /* ---- the config ---- */
    toml_table_t* parsed = NULL;
    TOMLH_READ_FROM_FILE(parsed, config);
    config_keys_log(parsed);
    map_download_configure(parsed);
    sky_configure(parsed);

    toml_table_t* srv_tab;
    TOMLH_GET_TABLE(parsed, srv_tab, "server");
    if (profile_is_075()) {
        ext075_configure(parsed);
        master075_configure(parsed);
    }

    /* ---- [server] ---- */
    char* server_name;
    TOMLH_GET_STRING(srv_tab, server_name, "name", kGameToken, 1);
    server_name = expand_game_name(server_name, server_name != kGameToken);
    {
        const char* env = env_text("SP_SERVER_NAME");
        if (env != NULL) {
            free(server_name);
            server_name = strdup(env);
        }
    }

    int port;
    TOMLH_GET_INT(srv_tab, port, "port", DEFAULT_SERVER_PORT, 0);
    {
        const char* v = flag_value(argc, argv, "--port", 0);
        if (v != NULL)
            port = (int) (uint16_t) strtol(v, NULL, 10);
    }

    int master;
    int gamemode;
    int capture_limit;
    int aim_assist;
    TOMLH_GET_BOOL(srv_tab, master, "master", 1, 0);
    TOMLH_GET_INT(srv_tab, gamemode, "gamemode", 0, 0);
    TOMLH_GET_INT(srv_tab, capture_limit, "capture_limit", 10, 0);
    TOMLH_GET_BOOL(srv_tab, aim_assist, "aim_assist", 1, 1);

    const int old_profile = profile_is_075();
    const int cap         = old_profile ? PROFILE_075_MAX_PLAYERS : SERVER_MAX_PLAYERS;
    int       max_players = cap;
    {
        toml_datum_t d = toml_int_in(srv_tab, "max_players");
        if (d.ok) {
            if (d.u.i > cap) {
                LOG_WARNING("%s [server] max_players = %lld: the %s profile takes %d at most", config,
                            (long long) d.u.i, old_profile ? "0.75" : "1.0", cap);
            } else if (d.u.i < 1) {
                LOG_WARNING("%s [server] max_players = %lld: at least 1, using %d", config, (long long) d.u.i, cap);
            } else {
                max_players = (int) d.u.i;
            }
        }
    }

    {
        const char* env = env_text("SP_AIM_ASSIST");
        if (env != NULL)
            aim_assist = atoi(env) != 0;
    }
    get_server()->aim_assist = aim_assist ? 1 : 0;
    LOG_INFO("Gamepad aim assist: %s", aim_assist ? "allowed" : "forbidden");

    int fog_distance;
    TOMLH_GET_INT(srv_tab, fog_distance, "fog_distance", 128, 1);

    string_node_t* map_list  = NULL;
    int            map_count = 0;
    TOMLH_GET_STRING_ARRAY_AS_DL(srv_tab, map_list, map_count, "maps", 0);
    if (map_count == 0) {
        LOG_ERROR("No maps defined in %s [server] maps array", config);
        LOG_ERROR("Please add at least one map to the 'maps' array in your config");
        exit(EXIT_FAILURE);
    }

    const char* rotation_text;
    TOMLH_GET_STRING(srv_tab, rotation_text, "map_rotation_mode", kTomlMode, 0);
    map_rotation_mode_t rotation = MAP_ROTATION_TOML_DEFINED;
    if (strcmp(rotation_text, "alphabetic") == 0)
        rotation = MAP_ROTATION_ALPHABETIC;
    else if (strcmp(rotation_text, "random") == 0)
        rotation = MAP_ROTATION_RANDOM;
    else if (strcmp(rotation_text, "toml") != 0)
        LOG_WARNING("Unknown map_rotation_mode '%s', defaulting to toml", rotation_text);

    /* ---- preset ---- */
    const char* preset;
    TOMLH_GET_STRING(srv_tab, preset, "preset", kNoText, 1);
    {
        const char* v = flag_value(argc, argv, "--preset", 1);
        if (v != NULL)
            preset = v;
        const char* env = env_text("SP_PRESET");
        if (env != NULL)
            preset = env;
    }
    if (preset[0] != '\0') {
        toml_table_t* all = toml_table_in(parsed, "presets");
        toml_table_t* one = all != NULL ? toml_table_in(all, preset) : NULL;
        if (one == NULL) {
            LOG_ERROR("Preset '%s' is not in %s [presets.%s]", preset, config, preset);
            exit(EXIT_FAILURE);
        }
        int pmode = gamemode, plimit = capture_limit, paim = aim_assist, pfog = fog_distance;
        TOMLH_GET_INT(one, gamemode, "gamemode", pmode, 1);
        TOMLH_GET_INT(one, capture_limit, "capture_limit", plimit, 1);
        TOMLH_GET_BOOL(one, aim_assist, "aim_assist", paim, 1);
        TOMLH_GET_INT(one, fog_distance, "fog_distance", pfog, 1);
        maps_from_table(one, "maps", &map_list, &map_count);
        get_server()->aim_assist = aim_assist ? 1 : 0;
        LOG_INFO("Preset: %s", preset);
        if (map_list == NULL) {
            LOG_ERROR("Preset '%s' has no maps", preset);
            exit(EXIT_FAILURE);
        }
    }

    /* ---- fog ---- */
    {
        const char* env = env_text("SP_FOG_DISTANCE");
        if (env != NULL)
            fog_distance = atoi(env);
        if (fog_distance < 32 || fog_distance > 256) {
            LOG_WARNING("fog_distance %d is outside 32..256, using 128", fog_distance);
            fog_distance = 128;
        }
        if (profile_is_075() && fog_distance != 128) {
            LOG_WARNING("fog_distance %d ignored: the 0.75 profile's fog is 128, a 0.75 client's", fog_distance);
            fog_distance = 128;
        }
        get_server()->fog_distance = (uint16_t) fog_distance;
        LOG_INFO("Fog distance: %d blocks", fog_distance);
    }

    /* ---- command line: maps folders first, so --map can find maps in them ---- */
    for (int k = 1; k + 1 < argc; k++) {
        if (strcmp(argv[k], "--maps-dir") == 0) {
            map_set_user_dir(argv[k + 1]);
            LOG_STATUS("Player maps: %s", argv[k + 1]);
        }
    }

    for (int k = 1; k + 1 < argc; k++) {
        const char* opt = argv[k];
        const char* val = argv[k + 1];
        if (strcmp(opt, "--gamemode") == 0) {
            if (profile_is_075() && !profile_075_mode(val)) {
                LOG_ERROR("Game mode '%s' is not in the 0.75 profile (it has ctf, tc and babel)", val);
                exit(EXIT_FAILURE);
            }
            const gamemode_ops_t* mode = gamemode_find(val);
            if (mode == NULL) {
                LOG_ERROR("Unknown game mode '%s' (ctf, babel, arena, zombie, or a plugin Resources/plugins/%s.lua)",
                          val, val);
                exit(EXIT_FAILURE);
            }
            gamemode = mode->id;
        } else if (strcmp(opt, "--classes") == 0) {
            get_server()->classes_flag = atoi(val) != 0 ? 1 : 2;
        } else if (strcmp(opt, "--first-infected") == 0) {
            int n = strcmp(val, "auto") == 0 ? 0 : atoi(val);
            n     = n < 0 ? 0 : (n > 64 ? 64 : n);
            get_server()->first_infected_flag = (uint8_t) (n == 0 ? 255 : n);
        } else if (strcmp(opt, "--map") == 0) {
            char        folder[MAP_NAME_MAX + 1];
            const char* name = val;
            int         plain = strchr(val, '/') == NULL && strchr(val, '\\') == NULL;
            if (plain && map_name_ok(val)) {
                if (map_resolve_alias(val, folder, sizeof folder, 1))
                    name = folder;
                (void) map_download_now(name);
            }
            char path[512];
            map_file_path(path, sizeof path, name, "vxl");
            if (!plain || !file_exists(path)) {
                LOG_ERROR("Map '%s' not found (%s)", val, path);
                exit(EXIT_FAILURE);
            }
            free_maps(&map_list, &map_count);
            append_map(&map_list, &map_count, name);
        }
    }

    if (profile_is_075()) {
        const gamemode_ops_t* have = gamemode_ops_of((uint8_t) gamemode);
        if (have == NULL || !profile_075_mode(have->name)) {
            LOG_WARNING("Game mode '%s' of %s is not in the 0.75 profile (it has ctf, tc and babel): playing ctf",
                        have != NULL ? have->name : "unknown", config);
            const gamemode_ops_t* ctf = gamemode_find("ctf");
            if (ctf != NULL)
                gamemode = ctf->id;
        }
    }

    install_rotation(&map_list, &map_count);
    if (map_list == NULL) {
        LOG_ERROR("None of the maps of %s [server] maps is installed%s", config,
                  map_download_enabled() ? ", and they could not be downloaded" : "");
        LOG_ERROR("Copy their folders from https://github.com/ngspades/maps (maps/<Name>/) into Resources/maps/, or "
                  "start with --maps-dir <folder>%s",
                  map_download_enabled() ? "" : ", or set [maps] download = true");
        exit(EXIT_FAILURE);
    }

    /* a mode may take only some maps */
    const gamemode_ops_t* chosen = gamemode_ops_of((uint8_t) gamemode);
    if (chosen != NULL && chosen->map_fits != NULL) {
        string_node_t *it, *tmp;
        DL_FOREACH_SAFE(map_list, it, tmp)
        {
            if (chosen->map_fits(it->string))
                continue;
            LOG_WARNING("Map '%s' does not suit the %s mode, skipped", it->string, chosen->name);
            DL_DELETE(map_list, it);
            free(it->string);
            free(it);
            map_count--;
        }
        if (map_list == NULL) {
            const struct game_mode_info* info = game_mode_find(chosen->name);
            if (info != NULL) {
                int total = game_mode_map_count(info);
                for (int j = 0; j < total; j++)
                    append_map(&map_list, &map_count, info->maps[j]);
                install_rotation(&map_list, &map_count);
            }
            if (map_list == NULL) {
                LOG_ERROR("No map suits the %s mode", chosen->name);
                exit(EXIT_FAILURE);
            }
        }
    }
    LOG_INFO("Mode: %s, map: %s", chosen != NULL ? chosen->name : "unknown", map_list->string);

    /* ---- messages ---- */
    static const int delays_default[5] = {1, 5, 10, 30, 60};
    int              delays_tmp[5];
    static uint8_t   delays[5];
    TOMLH_GET_INT_ARRAY(srv_tab, delays_tmp, "periodic_delays", 5, delays_default, 1);
    for (int k = 0; k < 5; k++)
        delays[k] = (uint8_t) delays_tmp[k];

    string_node_t* welcome  = NULL;
    string_node_t* periodic = NULL;
    int            n_welcome = 0, n_periodic = 0;
    TOMLH_GET_STRING_ARRAY_AS_DL(srv_tab, welcome, n_welcome, "welcome_messages", 1);
    TOMLH_GET_STRING_ARRAY_AS_DL(srv_tab, periodic, n_periodic, "periodic_messages", 1);
    {
        string_node_t* it;
        DL_FOREACH(welcome, it) it->string = expand_game_name(it->string, 1);
        DL_FOREACH(periodic, it) it->string = expand_game_name(it->string, 1);
    }

    /* ---- teams ---- */
    toml_table_t *teams, *team1, *team2;
    TOMLH_GET_TABLE(parsed, teams, "teams");
    TOMLH_GET_TABLE(teams, team1, "team1");
    TOMLH_GET_TABLE(teams, team2, "team2");
    char *name1, *name2;
    TOMLH_GET_STRING(team1, name1, "name", kBlueName, 0);
    TOMLH_GET_STRING(team2, name2, "name", kGreenName, 0);
    static const int blue[3]  = {0, 0, 255};
    static const int green[3] = {0, 255, 0};
    color_t          color1, color2;
    memset(&color1, 0, sizeof color1);
    memset(&color2, 0, sizeof color2);
    TOMLH_GET_RGB_COLOR(team1, color1, "color", blue, 0);
    TOMLH_GET_RGB_COLOR(team2, color2, "color", green, 0);

    /* ---- passwords ---- */
    toml_table_t* pw;
    TOMLH_GET_TABLE(parsed, pw, "passwords");
    const char *pw_manager, *pw_admin, *pw_mod, *pw_guard, *pw_trusted;
    TOMLH_GET_STRING(pw, pw_manager, "manager", kNoText, 0);
    TOMLH_GET_STRING(pw, pw_admin, "admin", kNoText, 0);
    TOMLH_GET_STRING(pw, pw_mod, "moderator", kNoText, 0);
    TOMLH_GET_STRING(pw, pw_guard, "guard", kNoText, 0);
    TOMLH_GET_STRING(pw, pw_trusted, "trusted", kNoText, 0);
    warn_default_passwords(pw_manager, pw_admin, pw_mod, pw_guard, pw_trusted);

    server_args args;
    memset(&args, 0, sizeof args);
    args.port                      = (uint16_t) port;
    args.connections               = (uint32_t) max_players;
    args.channels                  = 2;
    args.in_bandwidth              = 0;
    args.out_bandwidth             = 0;
    args.master                    = (uint8_t) master;
    args.map_list                  = map_list;
    args.map_count                 = (uint8_t) map_count;
    args.welcome_message_list      = welcome;
    args.welcome_message_list_len  = (uint8_t) n_welcome;
    args.periodic_message_list     = periodic;
    args.periodic_message_list_len = (uint8_t) n_periodic;
    args.periodic_delays           = delays;
    args.manager_password          = pw_manager;
    args.admin_password            = pw_admin;
    args.mod_password              = pw_mod;
    args.guard_password            = pw_guard;
    args.trusted_password          = pw_trusted;
    args.server_name               = server_name;
    args.team1_name                = name1;
    args.team2_name                = name2;
    args.team1_color               = color1;
    args.team2_color               = color2;
    args.gamemode                  = (uint8_t) gamemode;
    args.capture_limit             = (uint8_t) capture_limit;
    args.map_rotation_mode         = rotation;
    args.preset_name               = preset;

    /* ---- the remaining command line ---- */
    server_t* srv = get_server();
    if (has_flag(argc, argv, "--listen") || has_flag(argc, argv, "--server"))
        srv->listen_mode = 1;
    if (has_flag(argc, argv, "--listen"))
        srv->listen_private = 1;
    if (has_flag(argc, argv, "--public"))
        srv->listen_private = 0;

    {
        const char* code = flag_value(argc, argv, "--join-code", 1);
        if (code == NULL)
            code = env_text("SP_JOIN_CODE");
        if (code != NULL) {
            char norm[sizeof srv->join_code];
            if (p2p_code_norm(code, norm, sizeof norm)) {
                char shown[16];
                snprintf(srv->join_code, sizeof srv->join_code, "%s", norm);
                p2p_code_display(norm, shown, sizeof shown);
                LOG_STATUS("Join code: %s", shown);
            } else {
                LOG_WARNING("--join-code %s: a code is eight letters and digits (like HK4M-7TRW)", code);
            }
        }
    }

    int startup_bots = 0;
    for (int k = 1; k < argc; k++) {
        if (strcmp(argv[k], "--bots") == 0 && k + 1 < argc)
            startup_bots = atoi(argv[k + 1]);
        else if (strcmp(argv[k], "--bots-test") == 0)
            startup_bots = -1;
        else if (strcmp(argv[k], "--team-bots") == 0 && k + 2 < argc)
            bots_set_startup_teams(atoi(argv[k + 1]), atoi(argv[k + 2]));
    }

    {
        static char banner[PROFILE_REPORT_MAX][PROFILE_REPORT_LINE];
        int         lines = profile_report_lines((uint16_t) port, max_players, banner, PROFILE_REPORT_MAX);
        for (int k = 0; k < lines; k++)
            LOG_INFO("%s", banner[k]);
    }

    server_start(args, startup_bots);

    free(server_name);
    if (name1 != kBlueName)
        free(name1);
    if (name2 != kGreenName)
        free(name2);
    {
        const char* const owned[5] = {pw_manager, pw_admin, pw_mod, pw_guard, pw_trusted};
        for (int k = 0; k < 5; k++) {
            if (owned[k] != kNoText)
                free((void*) owned[k]);
        }
    }
    if (rotation_text != kTomlMode)
        free((void*) rotation_text);
    toml_free(parsed);
    return 0;
}
