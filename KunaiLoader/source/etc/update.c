#include "update.h"
#include "dol.h"
#include "../kunaigc/kunaigc.h"
#include "../packages/catalog.h"
#include <sodium/crypto_hash_sha256.h>
#include <stdlib.h>
#include <string.h>

// The flash build has size zero. Only the external DOL carries the pristine
// install image, loaded into framebuffer memory before VI initialization.
static const volatile struct {
    char marker[16];
    uint32_t size;
    unsigned char hash[32];
} descriptor = {"KunaiUpdateBase!", 0, {0}};
static unsigned char *image;

void capture_update(void)
{
    extern unsigned char __xfb[];
    size_t size = descriptor.size;
    if (size < 256 || size > 2 * 640 * 576 * 2)
        return;
    image = malloc(size);
    if (image)
        memcpy(image, __xfb, size);
}

const char *update_loader(bool install)
{
    if (!descriptor.size)
        return "Flash build. Boot the external KunaiLoader.dol to update.";
    if (!image)
        return "Update image unavailable.";
    unsigned char hash[32];
    size_t size = descriptor.size;
    if (!valid_boot_header(image, size) || crypto_hash_sha256(hash, image, size))
        return "Invalid update image.";
    for (unsigned i = 0; i < sizeof(hash); ++i)
        if (hash[i] != descriptor.hash[i])
            return "Update image verification failed.";
    if (!mount_flash())
        return "Cannot mount internal flash.";
    const char *error = flash_loader(&lfs, image, size, install);
    lfs_unmount(&lfs);
    return error;
}
