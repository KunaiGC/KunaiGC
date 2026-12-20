#include "../lfs/lfs.h"
#ifdef HW_DOL
#include "../ui.h"
#endif
#include <string.h>
#include "catalog.h"
#include "../etc/dol.h"

// Keep the previous file intact until a closed, byte-verified replacement
// can be committed with one atomic LittleFS rename.
const char *stage_verified(lfs_t *fs, const void *data, size_t size, const char *temp,
                           const char *target)
{
    lfs_file_t file;
    lfs_ssize_t used = lfs_fs_size(fs);
    if (used < 0 || (uint32_t)used >= fs->cfg->block_count ||
        size / fs->cfg->block_size + 3 > fs->cfg->block_count - used)
        return "Insufficient internal flash space.";
    if (lfs_file_open(fs, &file, temp, LFS_O_WRONLY | LFS_O_CREAT | LFS_O_EXCL) < 0)
        return "Cannot create staging file on flash.";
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
    if (!lfs_file_close(fs, &file) && offset == size && !lfs_rename(fs, temp, target))
        return NULL;
fail:
    lfs_remove(fs, temp);
    return "Flash write or verification failed.";
}

const char *save_start(lfs_t *fs, const void *data, size_t size)
{
    struct lfs_info info;
    if (lfs_stat(fs, "swiss.dol", &info) != LFS_ERR_NOENT)
        return "Internal START slot occupied or inaccessible.";
    return stage_verified(fs, data, size, "package.tmp", "swiss.dol");
}

// A read failure must never be treated as a different installed version.
static int compare_image(lfs_t *fs, const char *path, size_t start, const unsigned char *data,
                         size_t size)
{
    lfs_file_t file;
    if (lfs_file_open(fs, &file, path, LFS_O_RDONLY))
        return -1;
    int match = lfs_file_seek(fs, &file, start, LFS_SEEK_SET) == (lfs_soff_t)start ? 1 : -1;
    unsigned char buf[1024];
    for (size_t off = 0; match == 1 && off < size; off += sizeof(buf)) {
        size_t n = size - off < sizeof(buf) ? size - off : sizeof(buf);
        if (lfs_file_read(fs, &file, buf, n) != (lfs_ssize_t)n)
            match = -1;
        else if (memcmp(buf, data + off, n))
            match = 0;
    }
    return lfs_file_close(fs, &file) ? -1 : match;
}

const char *flash_loader(lfs_t *fs, const void *data, size_t size, bool install)
{
    const char *target = "/KunaiLoader.dol";
    if (!data || !valid_boot_header(data, size))
        return "Invalid loader image.";
    struct lfs_info info;
    int err = lfs_stat(fs, target, &info);
    if (err != LFS_ERR_NOENT && (err || info.type != LFS_TYPE_REG))
        return "Cannot inspect installed loader.";
    // Recovery passes no source flag. Also recognize an external distribution
    // manually installed in LittleFS: its second half is the compact image.
    if (!err && (info.size == size || info.size == 2 * size)) {
        int match = compare_image(fs, target, info.size - size, data, size);
        if (match < 0)
            return "Cannot read installed loader.";
        if (match)
            return "This KunaiLoader build is already installed.";
    }
    const char *temp = "/KunaiLoader.tmp";
    err = lfs_stat(fs, temp, &info);
    if (!err) {
        // A power loss can leave an empty or partially committed staging
        // file. Only reclaim a matching prefix after explicit confirmation.
        if (info.type != LFS_TYPE_REG || info.size > size ||
            compare_image(fs, temp, 0, data, info.size) != 1)
            return "Unrecognized KunaiLoader.tmp. Check flash before updating.";
        if (install && lfs_remove(fs, temp))
            return "Cannot clear interrupted update.";
    } else if (err != LFS_ERR_NOENT) {
        return "Cannot inspect update staging file.";
    }
    return install ? stage_verified(fs, data, size, temp, target) : NULL;
}
