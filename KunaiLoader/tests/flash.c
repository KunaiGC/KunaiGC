#include "../source/lfs/lfs.h"
#include "../source/packages/catalog.h"
#include "../source/etc/internal.h"
#include <assert.h>
#include "../source/etc/system_data.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

static unsigned char flash[4032][4096];
void netmon_settle(void) {}
static int writes_until_fault = -1;

static int read_block(const struct lfs_config *c, lfs_block_t b, lfs_off_t off, void *dst,
                      lfs_size_t n)
{
    (void)c;
    memcpy(dst, flash[b] + off, n);
    return 0;
}
static int program(const struct lfs_config *c, lfs_block_t b, lfs_off_t off, const void *src,
                   lfs_size_t n)
{
    (void)c;
    if (writes_until_fault == 0)
        return LFS_ERR_IO;
    if (writes_until_fault > 0)
        --writes_until_fault;
    memcpy(flash[b] + off, src, n);
    return 0;
}
static int erase(const struct lfs_config *c, lfs_block_t b)
{
    memset(flash[b], 0xff, c->block_size);
    return 0;
}
static int sync_flash(const struct lfs_config *c)
{
    (void)c;
    return 0;
}

lfs_t lfs;
static struct lfs_config config = {.read = read_block,
                                   .prog = program,
                                   .erase = erase,
                                   .sync = sync_flash,
                                   .read_size = 4,
                                   .prog_size = 256,
                                   .block_size = 4096,
                                   .block_count = 32,
                                   .cache_size = 2048,
                                   .lookahead_size = 16,
                                   .block_cycles = 500};
bool mount_flash(void) { return !lfs_mount(&lfs, &config); }

static void put(const char *path, const void *data, size_t size)
{
    lfs_file_t f;
    assert(!lfs_file_open(&lfs, &f, path, LFS_O_WRONLY | LFS_O_CREAT | LFS_O_TRUNC));
    assert(lfs_file_write(&lfs, &f, data, size) == (lfs_ssize_t)size);
    assert(!lfs_file_close(&lfs, &f));
}

static void test_ipl_install(void)
{
    IplTarget ref = {.device = "MMCE A", .path = "/ipl/pal.bin", .digest = {1}}, loaded;
    unsigned char *image = malloc(IPL_BYTES), *out = malloc(IPL_BYTES);
    assert(image && out);
    memset(image, 0x5a, IPL_BYTES);
    for (unsigned mib = 2; mib <= 16; mib *= 2) {
        config.block_count = mib * 256 - 64;
        assert(!lfs_format(&lfs, &config));
        assert(internal_ipl_supported() == (mib >= 4));
        assert(!internal_set_ipl(&ref));
        if (mib == 2) {
            assert(internal_install_ipl(&ref, image));
            assert(internal_ipl_target(&loaded) && !memcmp(&loaded, &ref, sizeof(ref)));
            continue;
        }
        assert(!internal_install_ipl(&ref, image));
        assert(internal_ipl_target(&loaded) && !strcmp(loaded.device, IPL_FLASH_DEVICE));
        assert(internal_set_ipl(&loaded));
        image[0] ^= 1;
        writes_until_fault = mib == 4 ? -1 : 15;
        assert(
            internal_install_ipl(&ref, image)); // no space on 4 MiB, simulated I/O error otherwise
        writes_until_fault = -1;
        image[0] ^= 1;
        assert(internal_read_ipl(&loaded, out) && !memcmp(image, out, IPL_BYTES));
        if (mib >= 8)
            assert(!internal_install_ipl(&ref, image));
        assert(!internal_set_ipl(NULL) && !internal_ipl_target(&loaded));
    }
    free(image);
    free(out);
    puts("2/4/8/16 MiB IPL installation, readback and failed replacement passed");
}

static void test_distribution(void)
{
    FILE *f = fopen("build/KunaiLoader.dol", "rb");
    assert(f && !fseek(f, 0, SEEK_END));
    size_t size = ftell(f) / 2;
    rewind(f);
    unsigned char *external = malloc(2 * size), *base = external + size;
    assert(external && fread(external, size, 2, f) == 2);
    fclose(f);
    config.block_count = 448;
    assert(!lfs_format(&lfs, &config) && mount_flash());
    put("/swiss.dol", external, 2 * size);
    assert(!lfs_unmount(&lfs));
    unsigned char *copy = internal_load("/swiss.dol");
    assert(copy);
    unsigned marker = external[0xed] << 16 | external[0xee] << 8 | external[0xef];
    assert(marker < size - 52 && memcmp(copy + marker + 16, external + marker + 16, 4));
    assert(!memcmp(copy + marker + 16, (unsigned char[4]){0}, 4));
    free(copy);
    assert(!internal_delete("/swiss.dol") && mount_flash());
    base[size - 1] ^= 1;
    put("/KunaiLoader.dol", base, size);
    base[size - 1] ^= 1;
    writes_until_fault = 15;
    assert(flash_loader(&lfs, base, size, true));
    writes_until_fault = -1;
    assert(!lfs_unmount(&lfs) && mount_flash());
    lfs_file_t file;
    assert(!lfs_file_open(&lfs, &file, "/KunaiLoader.dol", LFS_O_RDONLY));
    assert(lfs_file_read(&lfs, &file, external, size) == (lfs_ssize_t)size);
    assert(!lfs_file_close(&lfs, &file));
    assert(!memcmp(external, base, size - 1) && external[size - 1] != base[size - 1]);
    assert(!flash_loader(&lfs, base, size, true));
    assert(!lfs_unmount(&lfs) && mount_flash());
    assert(!lfs_file_open(&lfs, &file, "/KunaiLoader.dol", LFS_O_RDONLY));
    assert(lfs_file_read(&lfs, &file, external, size) == (lfs_ssize_t)size);
    assert(!memcmp(external, base, size) && !lfs_file_close(&lfs, &file));
    assert(!lfs_unmount(&lfs));
    free(external);
    puts("Production DOL, internal launch guard, failed write and retry passed");
}

int main(void)
{
    lfs_t fs;
    lfs_file_t file;
    unsigned char data[9501], copy[9501];
    memset(data, 0x4e, sizeof(data));
    assert(!lfs_format(&fs, &config) && !lfs_mount(&fs, &config));
    const char *slot = "/swiss.dol";
    assert(!dol_size(&fs, slot));
    assert(save_dol(&fs, slot, data, sizeof(flash), false));
    assert(!save_dol(&fs, slot, data, sizeof(data), false) && dol_size(&fs, slot) == sizeof(data));
    // Replacing keeps the old DOL until the new one is in place, also after
    // an interrupted write left its staging file.
    assert(!lfs_file_open(&fs, &file, "package.tmp", LFS_O_WRONLY | LFS_O_CREAT));
    assert(!lfs_file_close(&fs, &file));
    assert(save_dol(&fs, slot, data, sizeof(flash), false) && dol_size(&fs, slot) == sizeof(data));
    data[0] = 0x21;
    assert(!save_dol(&fs, slot, data, sizeof(data), false));
    assert(!lfs_file_open(&fs, &file, slot, LFS_O_RDONLY));
    assert(lfs_file_read(&fs, &file, copy, sizeof(copy)) == sizeof(data));
    assert(!memcmp(copy, data, sizeof(data)));
    assert(!lfs_file_close(&fs, &file));
    // An identical file is neither removed nor written again.
    writes_until_fault = 0;
    assert(!save_dol(&fs, slot, data, sizeof(data), true));
    writes_until_fault = -1;
    // Room that only exists once the old DOL is gone.
    size_t free_blocks = fs.cfg->block_count - lfs_fs_size(&fs);
    size_t large = (free_blocks - 2) * fs.cfg->block_size;
    assert(!flash_fits(&fs, large, 0) && flash_fits(&fs, large, sizeof(data)));
    data[0] = 0x35;
    assert(!save_dol(&fs, slot, data, sizeof(data), true) && dol_size(&fs, slot) == sizeof(data));
    // Other names work the same.
    assert(!save_dol(&fs, "/other.dol", data, sizeof(data), false));
    assert(!lfs_remove(&fs, "/other.dol"));
    data[0] = 0x4e;
    assert(!lfs_unmount(&fs));
    unsigned char dol[512] = {0};
    dol[2] = dol[0x92] = 1;
    dol[0x48] = dol[0xe0] = 0x80;
    dol[0x4a] = dol[0xe2] = 0x31;
    assert(mount_flash());
    put("/KunaiLoader.dol", dol, sizeof(dol));
    assert(!lfs_mkdir(&lfs, "/apps"));
    put("/apps/test.dol", dol, sizeof(dol));
    put("/apps/readme.txt", dol, sizeof(dol));
    assert(!lfs_unmount(&lfs));
    DolList page;
    assert(internal_list("/", 0, &page));
    assert(page.count == 2 && page.directory[0] && !strcmp(page.names[0], "apps"));
    assert(internal_list("/apps", 0, &page) && page.count == 1 &&
           !strcmp(page.names[0], "test.dol"));
    assert(!internal_load("/KunaiLoader.dol") && !internal_load("/swiss.dol"));
    assert(internal_set_key(KEY_X, "/KunaiLoader.dol"));
    assert(internal_set_key(KEY_X, "/apps/../KunaiLoader.dol"));
    assert(internal_set_key(KEY_X, "/swiss.dol"));
    BootPath path;
    KeyMap map;
    assert(!internal_default(path) && !internal_boot(KEY_X));
    assert(!internal_set_key(KEY_X, "/apps/test.dol"));
    assert(!internal_set_key(KEY_DEFAULT, "/apps/test.dol"));
    IplTarget ref = {.device = "SD2SP2", .path = "/ipl/pal.bin", .digest = {1, 2, 3}}, loaded;
    assert(!internal_ipl_target(&loaded));
    assert(!internal_set_ipl(&ref));
    assert(internal_ipl_target(&loaded) && !memcmp(&ref, &loaded, sizeof(ref)));
    strcpy(loaded.path, "/../bad.bin");
    assert(internal_set_ipl(&loaded));
    assert(internal_ipl_target(&loaded) && !memcmp(&ref, &loaded, sizeof(ref)));
    assert(!internal_set_ipl(NULL) && !internal_ipl_target(&loaded));
    assert(internal_default(path) && !strcmp(path, "/apps/test.dol"));
    assert(internal_keys(&map) && !strcmp(map.bindings[KEY_X], path));
    void *payload = internal_boot(KEY_X);
    assert(payload && !memcmp(payload, dol, sizeof(dol)));
    free(payload);
    assert(!internal_set_key(KEY_X, NULL) && !internal_boot(KEY_X));
    // START boots /swiss.dol without an assignment, and an assigned DOL first.
    assert(!internal_boot(KEY_START));
    assert(internal_keys(&map) && !map.legacy[KEY_START]);
    dol[300] = 7;
    assert(mount_flash());
    put("/swiss.dol", dol, sizeof(dol));
    assert(!lfs_unmount(&lfs));
    dol[300] = 0;
    payload = internal_boot(KEY_START);
    assert(payload && ((unsigned char *)payload)[300] == 7);
    free(payload);
    assert(internal_keys(&map) && map.legacy[KEY_START] && !map.bindings[KEY_START][0]);
    assert(!internal_set_key(KEY_START, "/apps/test.dol"));
    payload = internal_boot(KEY_START);
    assert(payload && !((unsigned char *)payload)[300]);
    free(payload);
    assert(!internal_delete("/swiss.dol"));
    assert(!internal_set_key(KEY_START, NULL) && !internal_boot(KEY_START));
    assert(mount_flash());
    put("/apps/test.dol", data, sizeof(data));
    assert(!lfs_file_open(&lfs, &file, "/KunaiLoader.dol", LFS_O_RDONLY));
    assert(lfs_file_read(&lfs, &file, copy, sizeof(copy)) == sizeof(dol));
    assert(!memcmp(copy, dol, sizeof(dol)) && !lfs_file_close(&lfs, &file));
    assert(!lfs_unmount(&lfs));
    assert(!internal_default(path) && !internal_boot(KEY_DEFAULT));
    unsigned free_before, total, free_after;
    assert(internal_space(&free_before, &total) && total == 128);
    assert(internal_delete("/KunaiLoader.dol") && internal_delete("/apps/../KunaiLoader.dol"));
    assert(internal_delete("/apps/readme.txt") && internal_delete("/apps"));
    assert(!internal_delete("/apps/test.dol"));
    assert(internal_keys(&map) && !map.bindings[KEY_DEFAULT][0]);
    assert(internal_space(&free_after, &total) && free_after > free_before);
    assert(mount_flash());
    assert(flash_loader(&lfs, dol, sizeof(dol), true));
    assert(flash_loader(&lfs, data, sizeof(data), true));
    dol[511] = 1;
    assert(!flash_loader(&lfs, dol, sizeof(dol), false));
    put("/KunaiLoader.tmp", data, sizeof(data));
    assert(flash_loader(&lfs, dol, sizeof(dol), true));
    assert(!lfs_file_open(&lfs, &file, "/KunaiLoader.dol", LFS_O_RDONLY));
    assert(lfs_file_read(&lfs, &file, copy, sizeof(copy)) == sizeof(dol));
    assert(copy[511] == 0 && !lfs_file_close(&lfs, &file));
    put("/KunaiLoader.tmp", dol, 256);
    assert(!lfs_unmount(&lfs) && mount_flash());
    assert(!flash_loader(&lfs, dol, sizeof(dol), false));
    assert(!flash_loader(&lfs, dol, sizeof(dol), true));
    assert(flash_loader(&lfs, dol, sizeof(dol), false));
    assert(!lfs_file_open(&lfs, &file, "/KunaiLoader.dol", LFS_O_RDONLY));
    assert(lfs_file_read(&lfs, &file, copy, sizeof(copy)) == sizeof(dol));
    assert(!memcmp(copy, dol, sizeof(dol)) && !lfs_file_close(&lfs, &file));
    memcpy(copy + sizeof(dol), dol, sizeof(dol));
    put("/KunaiLoader.dol", copy, 2 * sizeof(dol));
    assert(flash_loader(&lfs, dol, sizeof(dol), true));
    assert(!lfs_unmount(&lfs));
    assert(internal_theme() == -1);
    assert(!internal_set_theme(0x0123fe) && internal_theme() == 0x0123fe);
    assert(internal_set_theme(0x1000000) && internal_theme() == 0x0123fe);
    writes_until_fault = 0;
    assert(internal_set_theme(0xfedcba));
    writes_until_fault = -1;
    assert(internal_theme() == 0x0123fe);
    assert(!internal_set_theme(0) && internal_theme() == 0);
    assert(mount_flash());
    put("/KUNAIGC/theme.rgb", "xx", 2);
    assert(!lfs_unmount(&lfs) && internal_theme() == -1);
    assert(!internal_set_theme(0xffffff) && internal_theme() == 0xffffff);
    assert(!internal_set_theme(-1) && internal_theme() == -1);
    // The console shell color is stored separately from the menu theme.
    assert(internal_console() == -1);
    assert(!internal_set_console(0x202022) && internal_console() == 0x202022);
    assert(internal_theme() == -1 && internal_set_console(-2) && internal_console() == 0x202022);
    assert(!internal_set_theme(0x4f3f8f) && internal_console() == 0x202022);
    assert(!internal_set_console(-1) && internal_console() == -1 && internal_theme() == 0x4f3f8f);
    assert(!internal_set_theme(-1));
    // Boot preferences. A missing or damaged file means the default.
    assert(!internal_drive_debug() && !internal_set_drive_debug(true) && internal_drive_debug());
    writes_until_fault = 0;
    assert(internal_set_drive_debug(false));
    writes_until_fault = -1;
    assert(internal_drive_debug() && !internal_set_drive_debug(false) && !internal_drive_debug());
    assert(!internal_set_drive_debug(false) && internal_ipl_region() == REGION_CONSOLE);
    assert(!internal_set_ipl_region(REGION_JAPAN) && internal_ipl_region() == REGION_JAPAN);
    assert(internal_set_ipl_region(REGION_COUNT) && internal_ipl_region() == REGION_JAPAN);
    assert(!internal_set_ipl_region(REGION_USA) && internal_ipl_region() == REGION_USA);
    assert(mount_flash());
    put("/KUNAIGC/ipl-region", "\x07", 1);
    put("/KUNAIGC/drive-debug", "\x01\x01", 2);
    assert(!lfs_unmount(&lfs));
    assert(internal_ipl_region() == REGION_CONSOLE && !internal_drive_debug());
    assert(!internal_set_ipl_region(REGION_CONSOLE) && !internal_set_drive_debug(false));
    puts("Drive and IPL region preferences, damaged files and write failure passed");
    puts("LittleFS theme and console persistence, invalid file, write failure and reset passed");
    test_distribution();
    test_ipl_install();
    puts("Flash capacity, deletion, hotkey cleanup and staged loader update passed");
    puts("LittleFS START, browsing, free space, loader protection and hotkeys passed");
}
