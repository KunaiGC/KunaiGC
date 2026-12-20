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
const char *save_start(struct lfs *fs, const void *data, size_t size);
void hotkey_menu(void);
void *launch_menu(void);
const char *flash_loader(struct lfs *fs, const void *data, size_t size, bool install);
void flash_manager(void);
void refresh_flash(void);
