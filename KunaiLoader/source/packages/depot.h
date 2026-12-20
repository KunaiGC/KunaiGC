#pragma once
#include "catalog.h"

#define DEPOT_LIMIT 256
#define FILE_LIMIT 128

typedef struct {
    const char *slug, *name, *version, *filename, *hash;
    size_t size;
} Release;

typedef struct {
    char path[192];
    void *data;
    size_t size;
} InstallFile;

// Element zero is always the boot DOL. The caller selects its SD path.
typedef struct {
    size_t count;
    InstallFile files[FILE_LIMIT];
} Bundle;

size_t depot_list(const Release **out);
bool depot_download(const Release *release, Bundle *bundle, bool (*progress)(size_t));
void free_bundle(Bundle *bundle);
