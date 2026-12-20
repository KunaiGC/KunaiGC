#include "ipl_boot.h"
#include "../packages/storage_menu.h"
#include <sodium/crypto_hash_sha256.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

// Hash before wrapping. Only the executable portion has a known retail
// identifier, but the default is bound to the entire file the user selected.
const char *load_plain_ipl(IplTarget *target, bool pinned, const IplRevision **revision, void **out)
{
    *revision = NULL;
    *out = NULL;
    bool flash = !strcmp(target->device, IPL_FLASH_DEVICE);
    const Storage *card = flash ? NULL : card_named(target->device);
    if (!flash && !card)
        return "IPL source unavailable.";
    uint8_t *image = allocate_dol(IPL_BYTES);
    if (!image)
        return "Not enough memory to load the 2 MiB IPL.";
    uint8_t digest[crypto_hash_sha256_BYTES];
    const IplRevision *rev = NULL;
    const char *error = NULL;
    bool read_ok = flash ? internal_read_ipl(target, image)
                         : read_exact(card->read, target->path, image, IPL_BYTES);
    if (!read_ok)
        error = "Cannot read the complete IPL. Check the device and file size (2 MiB).";
    else if (!(rev = ipl_revision(image, IPL_BYTES)))
        error = !pinned && rom_revision(crc32(0, image, IPL_BYTES))
                    ? "Original ROM backup detected. Select a plain 2 MiB IPL for booting."
                    : "Unknown or damaged IPL. The boot code does not match a supported revision.";
    else if (!valid_bs2_layout(image, IPL_BYTES, rev))
        error = "Invalid IPL memory layout.";
    else if (crypto_hash_sha256(digest, image, IPL_BYTES))
        error = "Could not calculate the IPL checksum.";
    else if (pinned && memcmp(digest, target->digest, sizeof(digest)))
        error = "IPL changed since it was selected.";
    if (error) {
        free(image);
        return error;
    }
    memcpy(target->digest, digest, sizeof(digest));
    *revision = rev;
    *out = image;
    return NULL;
}

void *default_ipl(const IplRevision **revision)
{
    IplTarget target;
    *revision = NULL;
    if (!internal_ipl_target(&target))
        return NULL;
    void *image;
    if (load_plain_ipl(&target, true, revision, &image))
        return NULL;
    if (!wrap_bs2(image, IPL_BYTES, *revision)) {
        free(image);
        *revision = NULL;
        return NULL;
    }
    return image;
}

const char *preview_ipl(BootPath app)
{
    IplTarget target;
    const IplRevision *rev;
    if (!internal_ipl_target(&target))
        return NULL;
    void *image;
    if (load_plain_ipl(&target, true, &rev, &image))
        return NULL;
    free(image);
    snprintf(app, sizeof(BootPath), "IPL %s", rev->name);
    return !strcmp(target.device, IPL_FLASH_DEVICE) ? IPL_FLASH_DEVICE
                                                    : card_named(target.device)->name;
}
