/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 ngspades contributors */
#ifndef MAP_H
#define MAP_H

#include <Server/Structs/ServerStruct.h>
#include <Util/Queue.h>
#include <Util/Types.h>

uint8_t     map_load(server_t* server, const char* path, int map_size[3]);
void        map_set_user_dir(const char* dir);
const char* map_user_dir_get(void);
void        map_file_path(char* out, size_t size, const char* name, const char* ext);
int         map_ngmap_folder(char* out, size_t size, const char* name);

#endif
