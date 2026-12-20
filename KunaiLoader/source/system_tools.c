#include "system_tools.h"
#include "etc/console_io.h"
#include "kunaigc/kunaigc.h"
#include "packages/storage_menu.h"
#include "ui.h"
#include <ogc/system.h>
#include <sodium/crypto_hash_sha256.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <zlib.h>

extern u32 __SYS_GetRTC(u32 *ticks);
static const char *video_names[] = {"NTSC", "PAL", "MPAL"};

static int choose(const char *title, const char *const *items, unsigned count, const char *hint)
{
    unsigned pos = 0;
    for (;;) {
        ui_page(title, "");
        for (unsigned i = 0; i < count; ++i)
            ui_item(i, i == pos, CHIP, items[i], "");
        ui_hint(0, hint);
        ui_controls("Open", "Back", NAV_MOVE);
        u16 keys = ui_wait();
        if (keys & PAD_BUTTON_B)
            return -1;
        pos = ui_move(pos, count, keys);
        if (keys & PAD_BUTTON_A)
            return pos;
    }
}

static void report(const char *title, const char *detail)
{
    ui_message(title, detail);
    ui_controls("", "Back", NAV_NONE);
    while (!(ui_wait() & PAD_BUTTON_B)) {
    }
}

static const char *backup(const Storage *device, const char *kind, const void *data, size_t size,
                          BootPath path)
{
    snprintf(path, sizeof(BootPath), "/KUNAIGC/Backups/%s-%08X.bin", kind,
             (unsigned)crc32(0, data, size));
    ui_busy("Verifying backup", "Keep the card inserted and power on.");
    return save_verified(device->read, device->write, path, data, size);
}

static void save_sram(const Sram *before, const Sram *after, const Storage *card,
                      const char *source)
{
    if (after && !memcmp(before, after, sizeof(*before))) {
        message("No SRAM changes.");
        return;
    }
    if (!card)
        card = select_card("SRAM backup", true);
    if (!card)
        return;
    char detail[480];
    if (after) {
        if (source) {
            const char *leaf = strrchr(source, '/');
            leaf = leaf ? leaf + 1 : source;
            snprintf(detail, sizeof(detail),
                     "Back up current SRAM on %s, then restore all 64 bytes including card and "
                     "wireless IDs.\n%s\n\n%s",
                     card->name,
                     strncasecmp(leaf, "sram-", 5)
                         ? "Settings checksum only. Device IDs are unverified."
                         : "Full backup CRC verified.",
                     source);
        } else {
            snprintf(detail, sizeof(detail),
                     "Save and verify a backup on %s before writing settings.\n\nDevice IDs are "
                     "preserved. Keep power on and the card inserted.",
                     card->name);
        }
        if (!confirm(source ? "Restore SRAM?" : "Save SRAM settings?", detail))
            return;
    }
    BootPath path;
    const char *error = backup(card, "sram", before, sizeof(*before), path);
    if (error) {
        message(error);
        return;
    }
    bool ok = true;
    if (after) {
        ui_busy("Writing SRAM", "Verifying against the hardware...");
        ok = write_sram(before, after);
    }
    snprintf(detail, sizeof(detail), "%s\n\nBackup on %s\n%s",
             !after ? "64 bytes verified."
             : ok   ? "SRAM written and verified."
                    : "Write could not be verified. Check SRAM before continuing.",
             card->name, path);
    report(ok ? "SRAM Manager" : "SRAM warning", detail);
}

static void edit_sram(const Sram *before)
{
    static const char *const languages[] = {"English", "German",  "French",
                                            "Spanish", "Italian", "Dutch"};
    static const char *const names[] = {"Language", "Sound", "Progressive scan", "PAL60",
                                        "Screen position"};
    Sram edited = *before;
    unsigned pos = 0;
    for (;;) {
        const uint8_t *p = edited.bytes;
        char offset[16];
        snprintf(offset, sizeof(offset), "%+d", (int8_t)p[16]);
        const char *values[] = {languages[p[18]], p[19] & 4 ? "Stereo" : "Mono",
                                p[19] & 128 ? "On" : "Off", p[17] & 64 ? "On" : "Off", offset};
        ui_page("SRAM settings", memcmp(before, &edited, sizeof(edited)) ? "Unsaved" : "Current");
        for (unsigned i = 0; i < 5; ++i)
            ui_item(i, i == pos, NO_ICON, names[i], values[i]);
        ui_hint(0, "Changes take effect on the next boot.");
        ui_options("Save with backup", "", "");
        ui_controls("", "Discard", NAV_EDIT);
        u16 keys = ui_wait();
        if (keys & PAD_BUTTON_B)
            return;
        if (keys & PAD_BUTTON_X) {
            save_sram(before, &edited, NULL, NULL);
            return;
        }
        pos = ui_move(pos, 5, keys);
        if (keys & (PAD_BUTTON_LEFT | PAD_BUTTON_RIGHT))
            sram_edit(&edited, pos, keys & PAD_BUTTON_LEFT ? -1 : 1);
    }
}

static void sram_menu(void)
{
    static const char *const items[] = {"Backup SRAM", "Restore SRAM", "Edit settings"};
    for (;;) {
        Sram before, after;
        if (!read_sram(&before)) {
            message("Cannot read SRAM reliably.");
            return;
        }
        bool valid = sram_valid(&before);
        int action = choose("SRAM Manager", items, 3,
                            valid ? "64 bytes   Settings checksum OK"
                                  : "Invalid settings. Backup or restore a known good file.");
        if (action < 0)
            return;
        if (action == 0)
            save_sram(&before, NULL, NULL, NULL);
        if (action == 1) {
            const Storage *card = select_card("Restore SRAM", true);
            BootPath path;
            if (!card || !select_backup(card, path, SRAM_BYTES))
                continue;
            if (!read_exact(card->read, path, &after, sizeof(after)) ||
                !sram_backup_valid(path, &after)) {
                message("Cannot verify SRAM backup. No changes made.");
                continue;
            }
            save_sram(&before, &after, card, path);
        }
        if (action == 2) {
            if (valid)
                edit_sram(&before);
            else
                message("Restore valid settings before editing.");
        }
    }
}

static void inspect_rom(bool dump)
{
    const Storage *card = dump ? select_card("Backup original IPL", true) : NULL;
    if (dump && !card)
        return;
    uint8_t *image = allocate_dol(IPL_BYTES);
    if (!image || !read_ipl(image)) {
        free(image);
        message("IPL read canceled or inconsistent. Nothing saved.");
        return;
    }
    BootPath path = "";
    const char *error = dump ? backup(card, "ipl", image, IPL_BYTES, path) : NULL;
    if (error) {
        free(image);
        message(error);
        return;
    }
    unsigned crc = crc32(0, image, IPL_BYTES);
    const IplRevision *rev = rom_revision(crc);
    uint8_t digest[32];
    char hash[65], detail[420];
    crypto_hash_sha256(digest, image, IPL_BYTES);
    free(image);
    for (unsigned i = 0; i < sizeof(digest); ++i)
        snprintf(hash + 2 * i, 3, "%02x", digest[i]);
    snprintf(detail, sizeof(detail), "%s    2 MiB    CRC32 %08X\n\nSHA-256\n%.32s\n%s\n\n%s",
             rev ? rev->name : "Unknown ROM", crc, hash, hash + 32, path);
    report(dump ? "IPL backup verified" : "Original IPL", detail);
}

static void *boot_image(void)
{
    const Storage *card = select_card("Boot plain IPL", false);
    BootPath path;
    if (!card || !select_backup(card, path, IPL_BYTES))
        return NULL;
    ui_busy("Checking IPL", path);
    uint8_t *image = allocate_dol(IPL_BYTES);
    if (!image || !read_exact(card->read, path, image, IPL_BYTES)) {
        free(image);
        message("Cannot read the complete IPL.");
        return NULL;
    }
    const IplRevision *rev = ipl_revision(image, IPL_BYTES);
    if (!rev || !wrap_bs2(image, IPL_BYTES, rev)) {
        free(image);
        message("Unrecognized BS2. Select a supported plain 2 MiB IPL. Raw ROM backups cannot boot "
                "here.");
        return NULL;
    }
    char info[400];
    snprintf(info, sizeof(info),
             "%s    %s video\n%s\n\nExperimental RAM boot. A different TV standard may cause a "
             "blank screen. The IPL can change SRAM settings.",
             rev->name, video_names[rev->tv], path);
    if (!confirm("Start IPL from RAM?", info)) {
        free(image);
        return NULL;
    }
    VIDEO_SetBlack(true);
    VIDEO_Configure(rev->tv == PAL_TV    ? &TVPal528IntDf
                    : rev->tv == MPAL_TV ? &TVMpal480IntDf
                                         : &TVNtsc480IntDf);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    *(volatile u32 *)0x800000cc = rev->tv == PAL_TV    ? VI_PAL
                                  : rev->tv == MPAL_TV ? VI_MPAL
                                                       : VI_NTSC;
    DCFlushRange((void *)0x800000cc, 4);
    return image;
}

static void system_info(void)
{
    Sram s;
    char detail[460], rtc[48] = "Unavailable", ids[3][16];
    unsigned flash = kunai_get_jedecID();
    bool ok = read_sram(&s);
    u32 ticks;
    if (__SYS_GetRTC(&ticks))
        snprintf(rtc, sizeof(rtc), "%u seconds", (unsigned)ticks);
    for (int i = 0; i < 3; ++i) {
        u32 id;
        if (EXI_GetID(i, EXI_DEVICE_0, &id))
            snprintf(ids[i], sizeof(ids[i]), "%08X", (unsigned)id);
        else
            strcpy(ids[i], "Unavailable");
    }
    unsigned tv = VIDEO_GetCurrentTvMode();
    const char *mode = tv == VI_PAL       ? "PAL"
                       : tv == VI_NTSC    ? "NTSC"
                       : tv == VI_MPAL    ? "MPAL"
                       : tv == VI_EURGB60 ? "PAL60"
                                          : "Other";
    char bias[32] = "Unavailable";
    if (ok) {
        uint32_t value =
            (uint32_t)s.bytes[12] << 24 | s.bytes[13] << 16 | s.bytes[14] << 8 | s.bytes[15];
        snprintf(bias, sizeof(bias), "%d seconds", (int32_t)value);
    }
    snprintf(detail, sizeof(detail),
             "Console type    %08X    Video    %s\nFlash JEDEC    %06X\nRTC    %s\nRTC bias    "
             "%s\nSRAM    %s\n\nSlot A    %s\nSlot B    %s\nEXI 2    %s",
             (unsigned)SYS_GetConsoleType(), mode, flash, rtc, bias,
             !ok              ? "Unavailable"
             : sram_valid(&s) ? "Settings checksum OK"
                              : "Invalid settings",
             ids[0], ids[1], ids[2]);
    report("System Information", detail);
}

void *system_tools(void)
{
    static const char *const tools[] = {"IPL Manager", "SRAM Manager", "System Information",
                                        "Kunai Hardware"};
    static const char *const ipl[] = {"Inspect original IPL", "Backup original IPL",
                                      "Boot plain IPL from card"};
    for (;;) {
        int action = choose("System Tools", tools, 4, "Backups use SD or MMCE.");
        if (action < 0)
            return NULL;
        if (action == 0) {
            int option =
                choose("IPL Manager", ipl, 3, "Retail IPL images only. RAM boot is experimental.");
            if (option == 0 || option == 1)
                inspect_rom(option == 1);
            else if (option == 2) {
                void *image = boot_image();
                if (image)
                    return image;
            }
        } else if (action == 1)
            sram_menu();
        else if (action == 2)
            system_info();
        else
            hardware_menu();
    }
}
