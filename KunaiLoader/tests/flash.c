#include "../source/lfs/lfs.h"
#include "../source/packages/catalog.h"
#include <assert.h>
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

int main(void)
{
    struct lfs_config config = {.read = read_block,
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
    puts("\nInternal START slot tests passed");
}
