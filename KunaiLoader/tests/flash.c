#include "../source/lfs/lfs.h"
#include "../source/packages/catalog.h"
#include "../source/etc/internal.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

static unsigned char flash[32][4096];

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

int main(void)
{
    lfs_t fs;
    lfs_file_t file;
    unsigned char data[9501], copy[9501];
    memset(data, 0x4e, sizeof(data));
    assert(!lfs_format(&fs, &config) && !lfs_mount(&fs, &config));
    assert(save_start(&fs, data, sizeof(flash)));
    assert(!save_start(&fs, data, sizeof(data)));
    assert(save_start(&fs, data, sizeof(data)));
    assert(!lfs_file_open(&fs, &file, "swiss.dol", LFS_O_RDONLY));
    assert(lfs_file_read(&fs, &file, copy, sizeof(copy)) == sizeof(data));
    assert(!memcmp(copy, data, sizeof(data)));
    assert(!lfs_file_close(&fs, &file) && !lfs_unmount(&fs));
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
    DolPage page;
    int space;
    assert(internal_list("/", 0, &page, &space) && space > 0 && space < 128);
    assert(page.count == 2 && page.directory[0] && !strcmp(page.names[0], "apps"));
    assert(internal_list("/apps", 0, &page, &space) && page.count == 1 &&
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
    assert(internal_default(path) && !strcmp(path, "/apps/test.dol"));
    assert(internal_keys(&map) && !strcmp(map.bindings[KEY_X], path));
    void *payload = internal_boot(KEY_X);
    assert(payload && !memcmp(payload, dol, sizeof(dol)));
    free(payload);
    assert(!internal_set_key(KEY_X, NULL) && !internal_boot(KEY_X));
    assert(mount_flash());
    put("/apps/test.dol", data, sizeof(data));
    assert(!lfs_file_open(&lfs, &file, "/KunaiLoader.dol", LFS_O_RDONLY));
    assert(lfs_file_read(&lfs, &file, copy, sizeof(copy)) == sizeof(dol));
    assert(!memcmp(copy, dol, sizeof(dol)) && !lfs_file_close(&lfs, &file));
    assert(!lfs_unmount(&lfs));
    assert(!internal_default(path) && !internal_boot(KEY_DEFAULT));
    puts("LittleFS START, browsing, free space, loader protection and hotkeys passed");
}
