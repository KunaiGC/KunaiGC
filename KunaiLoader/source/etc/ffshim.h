#pragma once

#include <ogc/disc_io.h>
#include <stddef.h>
#include "../packages/depot.h"

void *allocate_dol(uint64_t size);
extern DISC_INTERFACE mmce_a, mmce_b;
void *load_fat(DISC_INTERFACE *device, const char *path);
const char *save_fat(DISC_INTERFACE *device, const char *path, const void *data, size_t size);

const char *save_bundle(DISC_INTERFACE *device, const char *path, const Bundle *bundle);

extern DISC_INTERFACE mmce_write_a, mmce_write_b;

enum { KEY_DEFAULT, KEY_A, KEY_B, KEY_X, KEY_Y, KEY_LEFT, KEY_RIGHT, KEY_UP, KEY_COUNT };
typedef struct {
    const char *label, *fallback, *config;
} BootKey;
extern const BootKey boot_keys[KEY_COUNT];
typedef char BootPath[192];
typedef struct {
    BootPath bindings[KEY_COUNT];
    bool legacy[KEY_COUNT];
} KeyMap;
#define PAGE_ROWS 5
typedef struct {
    BootPath names[PAGE_ROWS];
    bool directory[PAGE_ROWS], more;
    unsigned count;
} DolPage;

void *load_boot(DISC_INTERFACE *device, unsigned key);
bool read_keys(DISC_INTERFACE *device, KeyMap *map);
bool list_dols(DISC_INTERFACE *device, const char *dir, unsigned page, DolPage *out);
const char *set_key(DISC_INTERFACE *device, unsigned key, const char *path);
const char *install_key(DISC_INTERFACE *device, const char *path, const Bundle *bundle,
                        unsigned key, bool dol_only);

void *load_selected(DISC_INTERFACE *device, const char *path);
bool default_path(DISC_INTERFACE *device, BootPath path);
const char *boot_preview(BootPath app);
bool valid_dol_path(const char *path);

bool list_files(DISC_INTERFACE *device, const char *dir, unsigned page, DolPage *out, size_t bin_size);
bool read_exact(DISC_INTERFACE *device, const char *path, void *out, size_t size);
const char *save_verified(DISC_INTERFACE *reader, DISC_INTERFACE *writer, const char *path,
                          const void *data, size_t size);
