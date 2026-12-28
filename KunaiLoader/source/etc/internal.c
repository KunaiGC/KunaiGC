#include "internal.h"
#include "system_data.h"
#include "../packages/catalog.h"
#include "dol.h"
#include "../kunaigc/kunaigc.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static bool allowed(const char *path)
{
    return valid_dol_path(path) && strcasecmp(path, "/KunaiLoader.dol");
}

bool internal_list(const char *dir, unsigned start, DolList *out)
{
    memset(out, 0, sizeof(*out));
    if (!mount_flash())
        return false;
    lfs_dir_t d;
    bool ok = lfs_dir_open(&lfs, &d, dir) == 0;
    if (ok) {
        struct lfs_info info;
        int result;
        while ((result = lfs_dir_read(&lfs, &d, &info)) > 0) {
            bool folder = info.type == LFS_TYPE_DIR;
            size_t len = strlen(info.name);
            if (info.name[0] == '.' ||
                strlen(dir) + (dir[1] != 0) + len >= sizeof(BootPath) ||
                (!folder && (len <= 4 || strcasecmp(info.name + len - 4, ".dol") ||
                             (!dir[1] && !strcasecmp(info.name, "KunaiLoader.dol")))))
                continue;
            if (out->total++ < start || out->count == LIST_ROWS)
                continue;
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
    // START also boots /swiss.dol, which needs no assignment.
    map->legacy[KEY_START] = ok && read_dol(boot_keys[KEY_START].fallback, NULL);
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
        if (!payload && key == KEY_START)
            read_dol(boot_keys[key].fallback, &payload);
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

static const char theme_file[] = "/KUNAIGC/theme.rgb", console_file[] = "/KUNAIGC/console.rgb";
static const char drive_file[] = "/KUNAIGC/drive-debug", region_file[] = "/KUNAIGC/ipl-region";

// A preference is valid only with its exact length.
static bool read_preference(const char *path, uint8_t *bytes, size_t length)
{
    if (!mount_flash())
        return false;
    lfs_file_t file;
    bool ok = !lfs_file_open(&lfs, &file, path, LFS_O_RDONLY);
    if (ok) {
        ok = lfs_file_size(&lfs, &file) == (lfs_soff_t)length &&
             lfs_file_read(&lfs, &file, bytes, length) == (lfs_ssize_t)length;
        ok = !lfs_file_close(&lfs, &file) && ok;
    }
    lfs_unmount(&lfs);
    return ok;
}

// NULL removes the file and restores the default.
static const char *write_preference(const char *path, const uint8_t *bytes, size_t length)
{
    if (!mount_flash())
        return "Cannot access Kunai Flash.";
    const char *error = store_setting(path, bytes, length);
    lfs_unmount(&lfs);
    return error;
}

static int read_rgb(const char *path)
{
    uint8_t bytes[3];
    return read_preference(path, bytes, sizeof(bytes)) ? bytes[0] << 16 | bytes[1] << 8 | bytes[2]
                                                       : -1;
}

// -1 removes the file.
static const char *write_rgb(const char *path, int rgb)
{
    if (rgb < -1 || rgb > 0xffffff)
        return "Invalid theme color.";
    uint8_t bytes[3] = {rgb >> 16, rgb >> 8, rgb};
    return write_preference(path, rgb < 0 ? NULL : bytes, sizeof(bytes));
}

int internal_theme(void) { return read_rgb(theme_file); }
const char *internal_set_theme(int rgb) { return write_rgb(theme_file, rgb); }
int internal_console(void) { return read_rgb(console_file); }
const char *internal_set_console(int rgb) { return write_rgb(console_file, rgb); }

bool internal_drive_debug(void)
{
    uint8_t on;
    return read_preference(drive_file, &on, 1) && on == 1;
}

const char *internal_set_drive_debug(bool on)
{
    return write_preference(drive_file, on ? &(uint8_t){1} : NULL, 1);
}

IplRegion internal_ipl_region(void)
{
    uint8_t region;
    return read_preference(region_file, &region, 1) && region < REGION_COUNT ? region
                                                                             : REGION_CONSOLE;
}

const char *internal_set_ipl_region(IplRegion region)
{
    if ((unsigned)region >= REGION_COUNT)
        return "Invalid IPL region.";
    uint8_t byte = region;
    return write_preference(region_file, region == REGION_CONSOLE ? NULL : &byte, 1);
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

static bool large_flash(void)
{
    return lfs.cfg->block_count * lfs.cfg->block_size >= 4 * 1024 * 1024 - KUNAI_OFFS;
}

bool internal_ipl_supported(void)
{
    if (!mount_flash())
        return false;
    bool supported = large_flash();
    lfs_unmount(&lfs);
    return supported;
}

// One atomic rename commits both the setting and the original image.
typedef struct {
    IplTarget target;
    uint8_t image[IPL_BYTES];
} InstalledIpl;

static bool read_setting(IplTarget *target, void *image)
{
    if (!mount_flash())
        return false;
    lfs_file_t file;
    bool ok = !lfs_file_open(&lfs, &file, ipl_setting, LFS_O_RDONLY);
    if (ok) {
        IplTarget header;
        lfs_soff_t size = lfs_file_size(&lfs, &file);
        ok = lfs_file_read(&lfs, &file, &header, sizeof(header)) == sizeof(header) &&
             valid_target(&header);
        if (ok && !strcmp(header.device, IPL_FLASH_DEVICE)) {
            ok = large_flash() && size == sizeof(InstalledIpl);
            if (ok && image)
                ok = !memcmp(target, &header, sizeof(header)) &&
                     lfs_file_read(&lfs, &file, image, IPL_BYTES) == IPL_BYTES;
        } else {
            ok = ok && !image && size == sizeof(header);
        }
        ok = !lfs_file_close(&lfs, &file) && ok;
        if (ok)
            *target = header;
    }
    lfs_unmount(&lfs);
    return ok;
}

bool internal_ipl_target(IplTarget *target) { return read_setting(target, NULL); }

bool internal_read_ipl(const IplTarget *target, void *image)
{
    IplTarget expected = *target;
    return image && read_setting(&expected, image);
}

const char *internal_set_ipl(const IplTarget *target)
{
    if (target && (!valid_target(target) || !strcmp(target->device, IPL_FLASH_DEVICE)))
        return "Invalid IPL device or path.";
    if (!mount_flash())
        return "Cannot access internal flash.";
    const char *error = store_setting(ipl_setting, target, sizeof(*target));
    lfs_unmount(&lfs);
    return error;
}

const char *internal_install_ipl(const IplTarget *target, const void *image)
{
    if (!target || !valid_target(target) || !image)
        return "Invalid IPL image or path.";
    if (!mount_flash())
        return "Cannot access internal flash.";
    const char *error = "IPL installation requires at least 4 MiB of Kunai Flash.";
    if (!large_flash())
        goto done;
    InstalledIpl *copy = malloc(sizeof(*copy));
    error = "Insufficient memory for IPL installation.";
    if (!copy)
        goto done;
    copy->target = *target;
    memset(copy->target.device, 0, sizeof(copy->target.device));
    strcpy(copy->target.device, IPL_FLASH_DEVICE);
    memcpy(copy->image, image, IPL_BYTES);
    error = "Cannot prepare IPL installation.";
    int result = lfs_mkdir(&lfs, "/KUNAIGC");
    if (!result || result == LFS_ERR_EXIST) {
        // Reserved staging path. Reclaim a partial write after power loss.
        const char *tmp = "/KUNAIGC/ipl-v1.tmp";
        struct lfs_info info;
        result = lfs_stat(&lfs, tmp, &info);
        if (result == LFS_ERR_NOENT ||
            (!result && info.type == LFS_TYPE_REG && !lfs_remove(&lfs, tmp)))
            error = stage_verified(&lfs, copy, sizeof(*copy), tmp, ipl_setting);
    }
    free(copy);
done:
    lfs_unmount(&lfs);
    return error;
}
