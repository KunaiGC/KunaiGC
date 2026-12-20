#include "ipl_boot.h"
#include "../packages/storage_menu.h"
#include <sodium/crypto_hash_sha256.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Hash before wrapping. Only the executable portion has a known retail
// identifier, but the default is bound to the entire file the user selected.
void *load_plain_ipl(IplTarget *target, bool pinned, const IplRevision **revision)
{
    *revision = NULL;
    bool flash = !strcmp(target->device, IPL_FLASH_DEVICE);
    const Storage *card = flash ? NULL : card_named(target->device);
    if (!flash && !card)
        return NULL;
    uint8_t *image = allocate_dol(IPL_BYTES);
    if (!image)
        return NULL;
    uint8_t digest[crypto_hash_sha256_BYTES];
    const IplRevision *rev = NULL;
    if (flash ? internal_read_ipl(target, image)
              : read_exact(card->read, target->path, image, IPL_BYTES))
        rev = ipl_revision(image, IPL_BYTES);
    if (!rev || crypto_hash_sha256(digest, image, IPL_BYTES) ||
        (pinned && memcmp(digest, target->digest, sizeof(digest)))) {
        free(image);
        return NULL;
    }
    memcpy(target->digest, digest, sizeof(digest));
    *revision = rev;
    return image;
}

void *default_ipl(const IplRevision **revision)
{
    IplTarget target;
    *revision = NULL;
    if (!internal_ipl_target(&target))
        return NULL;
    void *image = load_plain_ipl(&target, true, revision);
    if (image && !wrap_bs2(image, IPL_BYTES, *revision)) {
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
    void *image = load_plain_ipl(&target, true, &rev);
    if (!image)
        return NULL;
    free(image);
    snprintf(app, sizeof(BootPath), "IPL %s", rev->name);
    return !strcmp(target.device, IPL_FLASH_DEVICE) ? IPL_FLASH_DEVICE
                                                    : card_named(target.device)->name;
}
