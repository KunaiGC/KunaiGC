#pragma once
#include "ffshim.h"

bool internal_list(const char *dir, unsigned page, DolPage *out, int *free_kib);
bool internal_keys(KeyMap *map);
const char *internal_set_key(unsigned key, const char *path);
bool internal_default(BootPath path);
void *internal_load(const char *path);
void *internal_boot(unsigned key);
