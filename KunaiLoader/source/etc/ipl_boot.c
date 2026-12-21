#include "ipl_boot.h"
#include "../packages/storage_menu.h"
#include <sodium/crypto_hash_sha256.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

// Hash before decoding and wrapping. Only the executable portion has a known
// retail identifier, but the default is bound to the entire file the user
// selected. Encrypted ROM dumps and decrypted images are both accepted.
const char *load_ipl(IplTarget *target, bool pinned, LoadedIpl *out)
{
    *out = (LoadedIpl){0};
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
    bool encrypted = false;
    uint32_t crc = 0;
    bool read_ok = flash ? internal_read_ipl(target, image)
                         : read_exact(card->read, target->path, image, IPL_BYTES);
    if (!read_ok)
        error = "Cannot read the complete IPL. Check the device and file size (2 MiB).";
    else if (crypto_hash_sha256(digest, image, IPL_BYTES))
        error = "Could not calculate the IPL checksum.";
    else if (pinned && memcmp(digest, target->digest, sizeof(digest)))
        error = "IPL changed since it was selected.";
    if (!error) {
        crc = crc32(0, image, IPL_BYTES);
        if (!(rev = ipl_decode(image, IPL_BYTES, &encrypted)))
            error = "Unknown or damaged IPL. The boot code does not match a supported revision.";
        else if (!valid_bs2_layout(image, IPL_BYTES, rev))
            error = "Invalid IPL memory layout.";
    }
    if (error) {
        free(image);
        return error;
    }
    memcpy(target->digest, digest, sizeof(digest));
    *out = (LoadedIpl){rev, image, crc, encrypted};
    return NULL;
}

void *bootable_ipl(LoadedIpl *ipl)
{
    // An image without a region choice boots unchanged.
    set_ipl_region(ipl->image, IPL_BYTES, ipl->revision, internal_ipl_region());
    if (wrap_bs2(ipl->image, IPL_BYTES, ipl->revision))
        return ipl->image;
    free(ipl->image);
    return NULL;
}

void *default_ipl(const IplRevision **revision)
{
    IplTarget target;
    *revision = NULL;
    if (!internal_ipl_target(&target))
        return NULL;
    LoadedIpl ipl;
    if (load_ipl(&target, true, &ipl))
        return NULL;
    void *image = bootable_ipl(&ipl);
    *revision = image ? ipl.revision : NULL;
    return image;
}

const char *preview_ipl(BootPath app)
{
    IplTarget target;
    if (!internal_ipl_target(&target))
        return NULL;
    LoadedIpl ipl;
    if (load_ipl(&target, true, &ipl))
        return NULL;
    free(ipl.image);
    snprintf(app, sizeof(BootPath), "IPL %s", ipl.revision->name);
    return !strcmp(target.device, IPL_FLASH_DEVICE) ? IPL_FLASH_DEVICE
                                                    : card_named(target.device)->name;
}
