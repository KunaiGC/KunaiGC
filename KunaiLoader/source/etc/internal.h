#pragma once
#include "ffshim.h"
#include "system_data.h"

// A 24-bit RGB value, or -1 for the original artwork and palette.
int internal_theme(void);
const char *internal_set_theme(int rgb);
// Console shell color in 24-bit RGB, or -1 to follow the menu theme.
int internal_console(void);
const char *internal_set_console(int rgb);
// Unlock the disc drive's debug commands at every boot. Off by default.
bool internal_drive_debug(void);
const char *internal_set_drive_debug(bool on);
// Region for NTSC IPLs. The console decides by default.
IplRegion internal_ipl_region(void);
const char *internal_set_ipl_region(IplRegion region);
bool internal_list(const char *dir, unsigned start, DolList *out);
bool internal_keys(KeyMap *map);
const char *internal_set_key(unsigned key, const char *path);
bool internal_default(BootPath path);
void *internal_load(const char *path);
void *internal_boot(unsigned key);
bool internal_space(unsigned *free_kib, unsigned *total_kib);
const char *internal_delete(const char *path);

// Card references contain only the header. Flash installs append the original 2 MiB image.
#define IPL_FLASH_DEVICE "Kunai Flash"
typedef struct {
    char device[16];
    BootPath path;
    uint8_t digest[32];
} IplTarget;
bool internal_ipl_target(IplTarget *target);
const char *internal_set_ipl(const IplTarget *target);
bool internal_ipl_supported(void);
const char *internal_install_ipl(const IplTarget *target, const void *image);
bool internal_read_ipl(const IplTarget *target, void *image);
