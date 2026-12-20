#include "../lfs/lfs.h"
#ifdef HW_DOL
#include "../ui.h"
#endif
#include <string.h>
#include "catalog.h"

// Caller mounts the existing Kunai filesystem. Never reformat it or replace
// the recovery loader, an installed START payload, or a stale staging file.
const char *save_start(lfs_t *fs, const void *data, size_t size)
{
    struct lfs_info info;
    lfs_file_t file;
    const char *temp = "package.tmp";
    if (lfs_stat(fs, "swiss.dol", &info) != LFS_ERR_NOENT)
        return "Internal START slot occupied or inaccessible.";
    lfs_ssize_t used = lfs_fs_size(fs);
    if (used < 0 || (uint32_t)used >= fs->cfg->block_count ||
        size / fs->cfg->block_size + 3 > fs->cfg->block_count - used)
        return "Insufficient internal flash space.";
    if (lfs_file_open(fs, &file, temp, LFS_O_WRONLY | LFS_O_CREAT | LFS_O_EXCL) < 0)
        return "Cannot create package.tmp on flash.";
    const unsigned char *p = data;
    size_t offset = 0;
    while (offset < size) {
        size_t n = size - offset > 8192 ? 8192 : size - offset;
#ifdef HW_DOL
        ui_progress("Writing internal flash", (unsigned)(100 * offset / size), "Keep power on.");
#endif
        if (lfs_file_write(fs, &file, p + offset, n) != (lfs_ssize_t)n)
            break;
        offset += n;
    }
    if (lfs_file_close(fs, &file) < 0 || offset != size)
        goto fail;
    if (lfs_file_open(fs, &file, temp, LFS_O_RDONLY) < 0)
        goto fail;
    unsigned char buf[1024];
    offset = 0;
    while (offset < size) {
        size_t n = size - offset > sizeof(buf) ? sizeof(buf) : size - offset;
        if (lfs_file_read(fs, &file, buf, n) != (lfs_ssize_t)n || memcmp(buf, p + offset, n))
            break;
        offset += n;
    }
    if (!lfs_file_close(fs, &file) && offset == size && !lfs_rename(fs, temp, "swiss.dol"))
        return NULL;
fail:
    lfs_remove(fs, temp);
    return "Flash write or verification failed.";
}
