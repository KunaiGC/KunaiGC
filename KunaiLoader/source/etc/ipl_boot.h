#pragma once
#include "internal.h"
#include "system_data.h"

typedef struct {
    const IplRevision *revision;
    void *image;    // Decrypted 2 MiB image
    uint32_t crc;   // CRC32 of the file as stored
    bool encrypted; // Raw ROM dump, descrambled in memory
} LoadedIpl;

const char *load_ipl(IplTarget *target, bool pinned, LoadedIpl *out);
// Apply the region setting and make the image bootable. Frees it on failure.
void *bootable_ipl(LoadedIpl *ipl);
void *default_ipl(const IplRevision **revision);
const char *preview_ipl(BootPath app);
