#include "dol.h"
#include "ffshim.h"
#include "netmon.h"
#include "../fatfs/ff.h"
#include "../fatfs/diskio.h"
#include <malloc.h>
#include <string.h>
#include <strings.h>

// FatFs exposes a single logical drive. Bind it for one boot attempt only.
static DISC_INTERFACE *drive;
static bool started, saving;

DSTATUS disk_status(BYTE pdrv)
{
    return pdrv == 0 && started && drive->isInserted(drive) ? 0 : STA_NOINIT;
}

DSTATUS disk_initialize(BYTE pdrv)
{
    if (pdrv != 0 || !drive)
        return STA_NOINIT;
    if (!started) {
        netmon_settle();
        started = drive->startup(drive);
    }
    return disk_status(pdrv);
}

DRESULT disk_read(BYTE pdrv, BYTE *buff, LBA_t sector, UINT count)
{
    if (pdrv != 0 || !started)
        return RES_NOTRDY;
    return drive->readSectors(drive, sector, count, buff) ? RES_OK : RES_ERROR;
}

void *allocate_dol(uint64_t size)
{
    // Reject truncated headers and sizes outside the loader's 19 MiB arena
    // before narrowing exFAT file lengths to 32 bits.
    return size >= 256 && size <= BOOT_LIMIT ? memalign(32, size) : NULL;
}

static bool unmount_drive(void)
{
    // Even a failed immediate mount registers the stack-allocated FATFS.
    f_mount(NULL, "", 0);
    bool ok = !started || drive->shutdown(drive);
    started = saving = false;
    drive = NULL;
    return ok;
}

DRESULT disk_write(BYTE pdrv, const BYTE *buff, LBA_t sector, UINT count)
{
    if (pdrv != 0 || !started)
        return RES_NOTRDY;
    if (!saving || !drive->writeSectors || !(drive->features & FEATURE_MEDIUM_CANWRITE))
        return RES_WRPRT;
    return drive->writeSectors(drive, sector, count, buff) ? RES_OK : RES_ERROR;
}

DRESULT disk_ioctl(BYTE pdrv, BYTE cmd, void *buff)
{
    (void)buff;
    if (pdrv != 0 || !started)
        return RES_NOTRDY;
    if (cmd != CTRL_SYNC)
        return RES_PARERR;
    return !drive->flush || drive->flush(drive) ? RES_OK : RES_ERROR;
}

const BootKey boot_keys[KEY_COUNT] = {
    [KEY_DEFAULT] = {"Default", "/KUNAIGC/ipl.dol", "/KUNAIGC/default.key"},
    [KEY_START] = {"START", "/swiss.dol", "/KUNAIGC/start.key"},
    [KEY_A] = {"A", "/a.dol", "/KUNAIGC/a.key"},
    [KEY_B] = {"B", "/b.dol", "/KUNAIGC/b.key"},
    [KEY_X] = {"X", "/x.dol", "/KUNAIGC/x.key"},
    [KEY_Y] = {"Y", "/y.dol", "/KUNAIGC/y.key"},
    [KEY_LEFT] = {"Left", "/left.dol", "/KUNAIGC/left.key"},
    [KEY_RIGHT] = {"Right", "/right.dol", "/KUNAIGC/right.key"},
    [KEY_UP] = {"Up", "/up.dol", "/KUNAIGC/up.key"},
};

static bool is_dol(const char *path)
{
    size_t n = strlen(path);
    return n > 4 && !strcasecmp(path + n - 4, ".dol");
}

bool valid_dol_path(const char *path)
{
    if (!path || path[0] != '/' || strlen(path) >= sizeof(BootPath) || !is_dol(path) ||
        strstr(path, "//") || strstr(path, "/../") || strstr(path, "/./") || strpbrk(path, ":\\"))
        return false;
    for (const unsigned char *p = (const unsigned char *)path; *p; ++p)
        if (*p < 32 || *p == 127)
            return false;
    return true;
}

static bool read_binding(const char *config, BootPath path)
{
    FIL file;
    path[0] = 0;
    if (f_open(&file, config, FA_READ) != FR_OK)
        return false;
    UINT n = 0;
    bool ok = f_size(&file) < sizeof(BootPath) &&
              f_read(&file, path, sizeof(BootPath) - 1, &n) == FR_OK && n == f_size(&file);
    f_close(&file);
    path[n] = 0;
    if (!ok || strlen(path) != n || !valid_dol_path(path)) {
        path[0] = 0;
        return false;
    }
    return true;
}

static void key_file(unsigned key, BootPath file, const char *extension)
{
    strcpy(file, boot_keys[key].config);
    strcpy(strrchr(file, '.'), extension);
}

static bool binding(unsigned key, BootPath path)
{
    // A power cut between renames leaves only the previous assignment.
    if (f_stat(boot_keys[key].config, NULL) == FR_NO_FILE) {
        BootPath backup;
        key_file(key, backup, ".bak");
        return read_binding(backup, path);
    }
    return read_binding(boot_keys[key].config, path);
}

bool read_keys(DISC_INTERFACE *device, KeyMap *map)
{
    FATFS fs;
    memset(map, 0, sizeof(*map));
    drive = device;
    bool ok = f_mount(&fs, "", 1) == FR_OK;
    if (ok) {
        for (unsigned i = 0; i < KEY_COUNT; ++i) {
            binding(i, map->bindings[i]);
            map->legacy[i] = f_stat(boot_keys[i].fallback, NULL) == FR_OK;
        }
    }
    unmount_drive();
    return ok;
}

bool list_dols(DISC_INTERFACE *device, const char *dir, unsigned start, DolList *out)
{
    return list_files(device, dir, start, out, 0);
}

bool list_files(DISC_INTERFACE *device, const char *dir, unsigned start, DolList *out,
                size_t bin_size)
{
    FATFS fs;
    DIR dp;
    FILINFO info;
    memset(out, 0, sizeof(*out));
    drive = device;
    bool ok = f_mount(&fs, "", 1) == FR_OK && f_opendir(&dp, dir) == FR_OK;
    if (ok) {
        while ((ok = f_readdir(&dp, &info) == FR_OK) && info.fname[0]) {
            bool folder = (info.fattrib & AM_DIR) != 0;
            size_t len = strlen(info.fname);
            bool match = bin_size ? info.fsize == bin_size && len > 4 &&
                                       !strcasecmp(info.fname + len - 4, ".bin")
                                  : is_dol(info.fname);
            // Names with a leading dot are hidden files, such as those macOS adds.
            if ((info.fattrib & (AM_HID | AM_SYS)) || info.fname[0] == '.' || (!folder && !match) ||
                strlen(dir) + strlen(info.fname) + 1 >= sizeof(BootPath))
                continue;
            if (out->total++ < start || out->count == LIST_ROWS)
                continue;
            strcpy(out->names[out->count], info.fname);
            out->directory[out->count++] = folder;
        }
        f_closedir(&dp);
    }
    unmount_drive();
    return ok;
}

static bool bootable(const char *path)
{
    FILINFO info;
    if (f_stat(path, &info) != FR_OK || (info.fattrib & AM_DIR) || info.fsize < 256 ||
        info.fsize > BOOT_LIMIT)
        return false;
    FIL dol;
    unsigned char header[256];
    UINT n = 0;
    if (f_open(&dol, path, FA_READ) != FR_OK)
        return false;
    FRESULT result = f_read(&dol, header, sizeof(header), &n);
    if (f_close(&dol) != FR_OK || result != FR_OK || n != sizeof(header) ||
        !valid_boot_header(header, info.fsize))
        return false;
    return true;
}

bool default_path(DISC_INTERFACE *device, BootPath path)
{
    FATFS fs;
    drive = device;
    bool found = false;
    if (f_mount(&fs, "", 1) == FR_OK) {
        found = binding(KEY_DEFAULT, path) && bootable(path);
        if (!found) {
            strcpy(path, boot_keys[KEY_DEFAULT].fallback);
            found = bootable(path);
        }
    }
    unmount_drive();
    return found;
}

static void *read_payload(const char *path, bool boot, size_t *length)
{
    FIL file;
    void *payload = NULL;
    if (f_open(&file, path, FA_READ) == FR_OK) {
        FSIZE_t size = f_size(&file);
        payload = allocate_dol(size);
        if (payload) {
            UINT bytes = 0;
            if (f_read(&file, payload, size, &bytes) != FR_OK || bytes != size ||
                (boot && !valid_boot_header(payload, size))) {
                free(payload);
                payload = NULL;
            } else if (length) {
                *length = size;
            }
        }
        f_close(&file);
    }
    return payload;
}

static void *load_path(DISC_INTERFACE *device, const char *path, unsigned key)
{
    FATFS fs;
    BootPath mapped;
    void *payload = NULL;
    drive = device;
    if (f_mount(&fs, "", 1) == FR_OK) {
        if (key < KEY_COUNT && binding(key, mapped))
            payload = read_payload(mapped, true, NULL);
        if (!payload)
            payload = read_payload(path, key < KEY_COUNT, NULL);
    }
    unmount_drive();
    return payload;
}

void *load_boot(DISC_INTERFACE *device, unsigned key)
{
    return key < KEY_COUNT ? load_path(device, boot_keys[key].fallback, key) : NULL;
}

void *load_selected(DISC_INTERFACE *device, const char *path, size_t *size)
{
    FATFS fs;
    drive = device;
    void *payload = f_mount(&fs, "", 1) == FR_OK ? read_payload(path, true, size) : NULL;
    unmount_drive();
    return payload;
}

void *load_fat(DISC_INTERFACE *device, const char *path)
{
    return load_path(device, path, KEY_COUNT);
}

static bool identical(const InstallFile *file)
{
    FIL in;
    if (f_open(&in, file->path, FA_READ) != FR_OK)
        return false;
    bool ok = f_size(&in) == file->size;
    unsigned char buf[1024];
    for (size_t off = 0; ok && off < file->size; off += sizeof(buf)) {
        UINT n = file->size - off < sizeof(buf) ? file->size - off : sizeof(buf);
        UINT got;
        ok = f_read(&in, buf, n, &got) == FR_OK && got == n &&
             !memcmp(buf, (const unsigned char *)file->data + off, n);
    }
    return f_close(&in) == FR_OK && ok;
}

static bool write_new(const char *path, const InstallFile *entry)
{
    char dir[sizeof(entry->path)];
    if (strlen(path) >= sizeof(dir))
        return false;
    strcpy(dir, path);
    for (char *p = dir + 1; (p = strchr(p, '/')); ++p) {
        *p = 0;
        FRESULT result = f_mkdir(dir);
        if (result != FR_OK && result != FR_EXIST)
            return false;
        *p = '/';
    }
    FIL file;
    const char *temp = "/KUNAI.TMP";
    if (f_open(&file, temp, FA_WRITE | FA_CREATE_NEW) != FR_OK)
        return false;
    UINT written = 0;
    FRESULT result = f_write(&file, entry->data, entry->size, &written);
    FRESULT close = f_close(&file);
    if (result == FR_OK && written == entry->size && close == FR_OK &&
        f_rename(temp, path) == FR_OK)
        return true;
    f_unlink(temp);
    return false;
}

static const char *update_key(unsigned key, const char *path)
{
    if (key >= KEY_COUNT || (path && !valid_dol_path(path)))
        return "Invalid boot path.";
    const char *target = boot_keys[key].config;
    BootPath old;
    BootPath temp, backup;
    key_file(key, temp, ".new");
    key_file(key, backup, ".bak");
    FRESULT state = f_stat(target, NULL);
    if (state == FR_NO_FILE && read_binding(backup, old)) {
        if (f_rename(backup, target) != FR_OK)
            return "Could not restore the previous assignment.";
        state = FR_OK;
    }
    bool exists = state == FR_OK;
    if (exists && !binding(key, old))
        return "Unrecognized .key file. Existing file kept.";
    if (!exists && state != FR_NO_FILE && state != FR_NO_PATH)
        return "Could not read the hotkey.";
    // Remove only recognized remnants of this button's completed transaction.
    if (exists && read_binding(backup, old) && f_unlink(backup) != FR_OK)
        return "Cannot remove previous hotkey backup.";
    if (read_binding(temp, old) && f_unlink(temp) != FR_OK)
        return "Cannot remove staged assignment.";
    if (!path)
        return !exists || f_unlink(target) == FR_OK ? NULL : "Could not clear the hotkey.";
    if (!bootable(path))
        return "Missing or invalid DOL.";
    if (exists && binding(key, old) && !strcmp(path, old))
        return NULL;
    InstallFile entry = {.data = (void *)path, .size = strlen(path)};
    if (!write_new(temp, &entry))
        return "Could not stage hotkey. Check the staged file and KUNAI.TMP.";
    if (exists && f_rename(target, backup) != FR_OK) {
        f_unlink(temp);
        return "Could not back up hotkey. Check the button backup.";
    }
    if (f_rename(temp, target) != FR_OK) {
        if (exists && f_rename(backup, target) != FR_OK)
            return "Restore previous hotkey from the button backup.";
        f_unlink(temp);
        return "Hotkey change failed.";
    }
    if (exists && f_unlink(backup) != FR_OK)
        return "Hotkey saved. Check the button backup.";
    return NULL;
}

static const char *finish_write(const char *error)
{
    if (!started && error)
        error = "Cannot start writer. Check device, card mode and write protection.";
    return unmount_drive() ? error : "Could not confirm device shutdown. Check card mode.";
}

const char *set_key(DISC_INTERFACE *device, unsigned key, const char *path)
{
    FATFS fs;
    drive = device;
    saving = true;
    const char *error = "Device unavailable or write protected.";
    if (f_mount(&fs, "", 1) == FR_OK && drive->writeSectors &&
        (drive->features & FEATURE_MEDIUM_CANWRITE))
        error = update_key(key, path);
    return finish_write(error);
}

static const char *install(DISC_INTERFACE *device, const char *path, const InstallFile *files,
                           size_t count, unsigned key)
{
    FATFS fs;
    bool skip[FILE_LIMIT] = {false};
    const char *error = "SD unavailable or write protected.";
    if (!count || count > FILE_LIMIT)
        return "Invalid package.";
    drive = device;
    saving = true;
    if (f_mount(&fs, "", 1) != FR_OK || !drive->writeSectors ||
        !(drive->features & FEATURE_MEDIUM_CANWRITE))
        goto done;

    // Check conflicts before writing. Reuse identical companion files only.
    error = "File conflict. Existing files were kept.";
    for (size_t i = 0; i < count; ++i) {
        const char *target = i ? files[i].path : path;
        if ((i && (!strcasecmp(target, path) || !strncasecmp(target, "/KUNAIGC/", 9))) ||
            !strcasecmp(target, "/KUNAI.TMP"))
            goto done;
        FRESULT status = f_stat(target, NULL);
        if (status == FR_NO_FILE || status == FR_NO_PATH)
            continue;
        if (!i || status != FR_OK || !identical(&files[i])) {
            if (i && !strcasecmp(target, "/swiss/patches/apploader.img"))
                error = "Apploader conflict. Use another card or select DOL only with Y.";
            goto done;
        }
        skip[i] = true;
    }
    // Commit the boot file last so a partial install cannot become bootable.
    error = "SD write failed. Check space and /KUNAI.TMP.";
    for (size_t i = 1; i < count; ++i)
        if (!skip[i] && !write_new(files[i].path, &files[i]))
            goto done;
    if (write_new(path, files)) {
        error = NULL;
        if (key < KEY_COUNT && update_key(key, path))
            error = "App saved. Check assignment in Boot hotkeys.";
    }
done:
    return finish_write(error);
}

const char *save_fat(DISC_INTERFACE *device, const char *path, const void *data, size_t size)
{
    InstallFile entry = {.data = (void *)data, .size = size};
    return install(device, path, &entry, 1, KEY_COUNT);
}

const char *save_bundle(DISC_INTERFACE *device, const char *path, const Bundle *bundle)
{
    return install(device, path, bundle->files, bundle->count, KEY_COUNT);
}

const char *install_key(DISC_INTERFACE *device, const char *path, const Bundle *bundle,
                        unsigned key, bool dol_only)
{
    if (!bundle->count || !valid_dol_path(path) || key > KEY_COUNT)
        return "Invalid assignment.";
    return install(device, path, bundle->files, dol_only ? 1 : bundle->count, key);
}

bool read_exact(DISC_INTERFACE *device, const char *path, void *out, size_t size)
{
    FATFS fs;
    FIL file;
    drive = device;
    bool ok = f_mount(&fs, "", 1) == FR_OK && f_open(&file, path, FA_READ) == FR_OK;
    if (ok) {
        UINT got = 0;
        ok = f_size(&file) == size && f_read(&file, out, size, &got) == FR_OK && got == size;
        ok = f_close(&file) == FR_OK && ok;
    }
    return unmount_drive() && ok;
}

static bool verify_backup(DISC_INTERFACE *device, const InstallFile *file)
{
    FATFS fs;
    drive = device;
    bool ok = f_mount(&fs, "", 1) == FR_OK && identical(file);
    return unmount_drive() && ok;
}

const char *save_verified(DISC_INTERFACE *reader, DISC_INTERFACE *writer, const char *path,
                          const void *data, size_t size)
{
    InstallFile file = {.data = (void *)data, .size = size};
    if (strlen(path) >= sizeof(file.path))
        return "Backup path too long.";
    strcpy(file.path, path);
    if (verify_backup(reader, &file))
        return NULL;
    const char *error = save_fat(writer, path, data, size);
    if (error)
        return error;
    return verify_backup(reader, &file) ? NULL : "Backup readback failed. Check the card.";
}
