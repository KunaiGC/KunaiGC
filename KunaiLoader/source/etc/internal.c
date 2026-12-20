#include "internal.h"
#include "dol.h"
#include "../kunaigc/kunaigc.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static bool allowed(const char *path)
{
    return valid_dol_path(path) && strcasecmp(path, "/KunaiLoader.dol");
}

bool internal_list(const char *dir, unsigned page, DolPage *out)
{
    memset(out, 0, sizeof(*out));
    if (!mount_flash())
        return false;
    lfs_dir_t d;
    bool ok = lfs_dir_open(&lfs, &d, dir) == 0;
    if (ok) {
        struct lfs_info info;
        unsigned skip = page * PAGE_ROWS;
        int result;
        while ((result = lfs_dir_read(&lfs, &d, &info)) > 0) {
            bool folder = info.type == LFS_TYPE_DIR;
            size_t len = strlen(info.name);
            if (!strcmp(info.name, ".") || !strcmp(info.name, "..") ||
                strlen(dir) + (dir[1] != 0) + len >= sizeof(BootPath) ||
                (!folder && (len <= 4 || strcasecmp(info.name + len - 4, ".dol") ||
                             (!dir[1] && !strcasecmp(info.name, "KunaiLoader.dol")))))
                continue;
            if (skip) {
                --skip;
                continue;
            }
            if (out->count == PAGE_ROWS) {
                out->more = true;
                break;
            }
            strcpy(out->names[out->count], info.name);
            out->directory[out->count++] = folder;
        }
        ok = lfs_dir_close(&lfs, &d) == 0 && result >= 0;
    }
    lfs_unmount(&lfs);
    return ok;
}

// Pass NULL for payload to validate just the header for preview or assignment.
static bool read_dol(const char *path, void **payload)
{
    lfs_file_t file;
    if (!allowed(path) || lfs_file_open(&lfs, &file, path, LFS_O_RDONLY))
        return false;
    lfs_soff_t size = lfs_file_size(&lfs, &file);
    unsigned char header[256];
    unsigned char *data = payload ? (size > 0 ? allocate_dol(size) : NULL) : header;
    lfs_soff_t n = payload ? size : (lfs_soff_t)sizeof(header);
    bool ok = size >= 256 && data && lfs_file_read(&lfs, &file, data, n) == n &&
              valid_boot_header(data, size);
    ok = lfs_file_close(&lfs, &file) == 0 && ok;
    if (payload) {
        // If a distribution DOL was saved under another name (e.g. START),
        // disable update capture in its in-memory descriptor before launch.
        if (ok && !memcmp(data + 0xe4, "KUNAIUP2", 8)) {
            uint32_t marker =
                (uint32_t)data[0xec] << 24 | data[0xed] << 16 | data[0xee] << 8 | data[0xef];
            if (marker >= 256 && marker <= (uint32_t)size - 52 &&
                !memcmp(data + marker, "KunaiUpdateBase!", 16))
                memset(data + marker + 16, 0, 4);
            else
                ok = false;
        }
        if (!ok)
            free(data);
        *payload = ok ? data : NULL;
    }
    return ok;
}

static bool binding(unsigned key, BootPath path)
{
    path[0] = 0;
    lfs_file_t file;
    int err = lfs_file_open(&lfs, &file, boot_keys[key].config, LFS_O_RDONLY);
    if (err)
        return err == LFS_ERR_NOENT;
    lfs_ssize_t n = lfs_file_read(&lfs, &file, path, sizeof(BootPath));
    if (lfs_file_close(&lfs, &file) || n < 0)
        return false;
    if (n < (lfs_ssize_t)sizeof(BootPath)) {
        path[n] = 0;
        if (strlen(path) == (size_t)n && allowed(path))
            return true;
    }
    path[0] = 0;
    return true;
}

bool internal_keys(KeyMap *map)
{
    memset(map, 0, sizeof(*map));
    if (!mount_flash())
        return false;
    bool ok = true;
    for (unsigned i = 0; i < KEY_COUNT && ok; ++i)
        ok = binding(i, map->bindings[i]);
    lfs_unmount(&lfs);
    return ok;
}

bool internal_default(BootPath path)
{
    if (!mount_flash())
        return false;
    bool ok = binding(KEY_DEFAULT, path) && read_dol(path, NULL);
    lfs_unmount(&lfs);
    return ok;
}

void *internal_load(const char *path)
{
    void *payload = NULL;
    if (mount_flash()) {
        read_dol(path, &payload);
        lfs_unmount(&lfs);
    }
    return payload;
}

void *internal_boot(unsigned key)
{
    void *payload = NULL;
    BootPath path;
    if (key < KEY_COUNT && mount_flash()) {
        if (binding(key, path))
            read_dol(path, &payload);
        lfs_unmount(&lfs);
    }
    return payload;
}

static const char *store_setting(const char *target, const void *data, size_t length)
{
    if (!data) {
        int result = lfs_remove(&lfs, target);
        return result && result != LFS_ERR_NOENT ? "Cannot clear internal assignment." : NULL;
    }
    int err = lfs_mkdir(&lfs, "/KUNAIGC");
    if (err && err != LFS_ERR_EXIST)
        return "Cannot create internal settings folder.";
    // LittleFS rename atomically replaces the old setting after close.
    const char *tmp = "/KUNAIGC/assignment.tmp";
    lfs_file_t file;
    if (lfs_file_open(&lfs, &file, tmp, LFS_O_WRONLY | LFS_O_CREAT | LFS_O_TRUNC))
        return "Cannot stage internal assignment.";
    lfs_ssize_t n = lfs_file_write(&lfs, &file, data, length);
    if (lfs_file_close(&lfs, &file) || n != (lfs_ssize_t)length || lfs_rename(&lfs, tmp, target)) {
        lfs_remove(&lfs, tmp);
        return "Cannot save internal assignment.";
    }
    return NULL;
}

const char *internal_set_key(unsigned key, const char *path)
{
    if (key >= KEY_COUNT || !mount_flash())
        return "Cannot access internal flash.";
    const char *error = path && !read_dol(path, NULL)
                            ? "Invalid or protected internal DOL."
                            : store_setting(boot_keys[key].config, path, path ? strlen(path) : 0);
    lfs_unmount(&lfs);
    return error;
}

bool internal_space(unsigned *free_kib, unsigned *total_kib)
{
    if (!mount_flash())
        return false;
    lfs_ssize_t used = lfs_fs_size(&lfs);
    bool ok = used >= 0 && (unsigned)used <= lfs.cfg->block_count;
    if (ok) {
        *total_kib = lfs.cfg->block_count * lfs.cfg->block_size / 1024;
        *free_kib = *total_kib - used * lfs.cfg->block_size / 1024;
    }
    lfs_unmount(&lfs);
    return ok;
}

const char *internal_delete(const char *path)
{
    if (!allowed(path))
        return "Invalid or protected DOL.";
    if (!mount_flash())
        return "Cannot mount internal flash.";
    struct lfs_info info;
    const char *error = NULL;
    if (lfs_stat(&lfs, path, &info) || info.type != LFS_TYPE_REG || lfs_remove(&lfs, path)) {
        error = "Cannot delete this DOL.";
    } else {
        for (unsigned i = 0; i < KEY_COUNT; ++i) {
            BootPath bound;
            if (!binding(i, bound) ||
                (!strcmp(bound, path) && lfs_remove(&lfs, boot_keys[i].config)))
                error = "DOL deleted. Check internal hotkeys for stale assignments.";
        }
    }
    lfs_unmount(&lfs);
    return error;
}

static const char ipl_setting[] = "/KUNAIGC/ipl-v1.cfg";

static bool valid_target(const IplTarget *target)
{
    size_t n = strnlen(target->path, sizeof(target->path));
    return target->device[0] && memchr(target->device, 0, sizeof(target->device)) && n > 5 &&
           n < sizeof(target->path) && target->path[0] == '/' &&
           !strcasecmp(target->path + n - 4, ".bin") && !strpbrk(target->path, ":\\") &&
           !strstr(target->path, "//") && !strstr(target->path, "/../") &&
           !strstr(target->path, "/./");
}

bool internal_ipl_target(IplTarget *target)
{
    if (!mount_flash())
        return false;
    lfs_file_t file;
    bool ok = lfs_file_open(&lfs, &file, ipl_setting, LFS_O_RDONLY) == 0;
    if (ok) {
        ok = lfs_file_size(&lfs, &file) == sizeof(*target) &&
             lfs_file_read(&lfs, &file, target, sizeof(*target)) == sizeof(*target) &&
             valid_target(target);
        ok = lfs_file_close(&lfs, &file) == 0 && ok;
    }
    lfs_unmount(&lfs);
    return ok;
}

const char *internal_set_ipl(const IplTarget *target)
{
    if (target && !valid_target(target))
        return "Invalid IPL device or path.";
    if (!mount_flash())
        return "Cannot access internal flash.";
    const char *error = store_setting(ipl_setting, target, sizeof(*target));
    lfs_unmount(&lfs);
    return error;
}
