#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

enum { SRAM_BYTES = 64, IPL_BYTES = 2 * 1024 * 1024 };
typedef struct {
    uint8_t bytes[SRAM_BYTES];
} Sram;
typedef enum { NTSC_TV, PAL_TV, MPAL_TV } TvFamily;
typedef struct {
    const char *name;
    TvFamily tv;
    uint32_t rom_crc, bs2_size;
    uint64_t bs2_hash;
} IplRevision;

// Region an NTSC IPL sees. REGION_CONSOLE leaves it to the hardware.
typedef enum { REGION_CONSOLE, REGION_USA, REGION_JAPAN, REGION_COUNT } IplRegion;

bool sram_valid(const Sram *s);
void sram_checksum(Sram *s);
bool sram_edit(Sram *s, unsigned field, int delta);
bool sram_backup_valid(const char *path, const Sram *s);
const IplRevision *rom_revision(uint32_t crc);
const IplRevision *ipl_revision(const uint8_t *image, size_t size);
void ipl_descramble(uint8_t *data, size_t offset, size_t length);
const IplRevision *ipl_decode(uint8_t *image, size_t size, bool *encrypted);
bool valid_bs2_layout(const uint8_t *image, size_t size, const IplRevision *rev);
// Whether the region can be chosen for this decrypted image.
bool ipl_has_region(const uint8_t *image, size_t size, const IplRevision *rev);
bool set_ipl_region(uint8_t *image, size_t size, const IplRevision *rev, IplRegion region);
bool wrap_bs2(uint8_t *image, size_t size, const IplRevision *rev);
