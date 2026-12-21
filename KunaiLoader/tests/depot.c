// Online test. Only the HTTP socket calls and the SD hardware are host-specific.
#include "../source/etc/ffshim.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned char disk[8192][512];
void netmon_settle(void) {}
static bool ready(DISC_INTERFACE *device)
{
    (void)device;
    return true;
}
static bool read_sd(DISC_INTERFACE *device, sec_t sector, sec_t count, void *data)
{
    (void)device;
    assert(sector + count <= 8192);
    memcpy(data, disk[sector], count * 512);
    return true;
}
static bool write_sd(DISC_INTERFACE *device, sec_t sector, sec_t count, const void *data)
{
    (void)device;
    assert(sector + count <= 8192);
    memcpy(disk[sector], data, count * 512);
    return true;
}
static DISC_INTERFACE sd = {.startup = ready,
                            .isInserted = ready,
                            .readSectors = read_sd,
                            .shutdown = ready,
                            .writeSectors = write_sd,
                            .features = FEATURE_MEDIUM_CANWRITE | FEATURE_MEDIUM_CANREAD};

static void format_sd(void)
{
    memset(disk, 0, sizeof(disk));
    unsigned char boot[] = {0xeb, 0x3c, 0x90, 'M', 'S', 'D', 'O', 'S', '5', '.',  '0', 0,
                            2,    1,    1,    0,   1,   64,  0,   0,   32,  0xf8, 32,  0};
    memcpy(disk[0], boot, sizeof(boot));
    memcpy(disk[0] + 54, "FAT16   ", 8);
    disk[0][510] = 0x55;
    disk[0][511] = 0xaa;
    memcpy(disk[1], (unsigned char[]){0xf8, 0xff, 0xff, 0xff}, 4);
}

int main(void)
{
    const Release *list[DEPOT_LIMIT];
    size_t count = depot_list(list);
    printf("Live catalog matched %zu trusted releases\n", count);
    fflush(stdout);
    int tested = 0;
    Bundle bundle = {0};
    for (size_t i = 0; i < count; ++i) {
        const Release *r = list[i];
        if (strcmp(r->slug, "swiss") && strcmp(r->slug, "cubiboot-new-ui"))
            continue;
        printf("Downloading %s %s\n", r->name, r->version);
        fflush(stdout);
        assert(depot_download(r, &bundle, NULL));
        assert(bundle.count == 2);
        assert(!strcmp(bundle.files[1].path, "/swiss/patches/apploader.img"));
        if (tested) {
            assert(save_bundle(&sd, "/b.dol", &bundle));
            assert(!load_fat(&sd, "/b.dol"));
            assert(!install_key(&sd, "/KUNAIGC/apps/swiss.dol", &bundle, KEY_B, true));
            void *second = load_boot(&sd, KEY_B);
            assert(second && !memcmp(second, bundle.files[0].data, bundle.files[0].size));
            free(second);
        }
        format_sd();
        assert(!install_key(&sd, "/KUNAIGC/ipl.dol", &bundle, KEY_X, false));
        void *mapped = load_boot(&sd, KEY_X);
        assert(mapped && !memcmp(mapped, bundle.files[0].data, bundle.files[0].size));
        free(mapped);
        for (size_t j = 0; j < bundle.count; ++j) {
            InstallFile *file = &bundle.files[j];
            void *data = load_fat(&sd, j ? file->path : "/KUNAIGC/ipl.dol");
            assert(data && !memcmp(data, file->data, file->size));
            free(data);
        }
        assert(!save_bundle(&sd, "/a.dol", &bundle));
        assert(save_bundle(&sd, "/a.dol", &bundle));
        free_bundle(&bundle);
        ++tested;
    }
    assert(tested == 2);
    puts("Dolphin Depot download, extraction and SD readback passed");
}
