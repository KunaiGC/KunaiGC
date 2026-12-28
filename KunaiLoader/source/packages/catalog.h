#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PACKAGE_LIMIT 24
#define INDEX_LIMIT 8192
#define DOL_LIMIT (16 * 1024 * 1024)

typedef struct {
    char name[37];
    char hash[65];
    size_t size;
} Package;

size_t parse_index(Package *out, const unsigned char *json, size_t length,
                   const unsigned char signature[64], const unsigned char key[32]);
bool match_hash(const char *hash, const unsigned char *data, size_t length);
bool valid_dol(const unsigned char *data, size_t length);
bool verify_package(const Package *package, const unsigned char *data);
int http_get(const char *ip, unsigned port, const char *host, const char *prefix, const char *file,
             void *output, size_t limit, bool (*progress)(size_t));
void *package_browser(void);
struct lfs;
const char *stage_verified(struct lfs *fs, const void *data, size_t size, const char *temp,
                           const char *target);
// Bytes of a file on flash, 0 if there is none, -1 if it cannot be read.
long dol_size(struct lfs *fs, const char *path);
// Whether a staged write of size bytes fits once reclaim bytes are freed.
bool flash_fits(struct lfs *fs, size_t size, size_t reclaim);
// Replaces an old file only after verification, unless remove_old gives that
// up to make room. An identical file is not written again.
const char *save_dol(struct lfs *fs, const char *path, const void *data, size_t size,
                     bool remove_old);
void hotkey_menu(void);
void *launch_menu(void);
const char *flash_loader(struct lfs *fs, const void *data, size_t size, bool install);
void flash_manager(void);
void refresh_flash(void);
