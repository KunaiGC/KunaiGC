#include "system_tools.h"
#include "etc/console_io.h"
#include "etc/ipl_boot.h"
#include "packages/catalog.h"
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
static const char *const ipl_regions[] = {"USA / Japan", "Europe / Australia", "Brazil"};
static const char *const ntsc_regions[REGION_COUNT] = {"Console", "USA, English",
                                                       "Japan, Japanese"};

// The caller keeps *pos, so a list reopens on the item chosen last.
static int choose(const char *title, const char *const *items, unsigned count, const char *hint,
                  unsigned *pos)
{
    for (;;) {
        ui_page(title, "");
        for (unsigned i = 0; i < count; ++i)
            ui_item(i, i == *pos, CHIP, items[i], "");
        ui_hint(0, hint);
        ui_controls("Open", "Back", NAV_MOVE);
        u16 keys = ui_wait();
        if (keys & PAD_BUTTON_B)
            return -1;
        *pos = ui_move(*pos, count, keys);
        if (keys & PAD_BUTTON_A)
            return *pos;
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
    unsigned pos = 0;
    for (;;) {
        Sram before, after;
        if (!read_sram(&before)) {
            message("Cannot read SRAM reliably.");
            return;
        }
        bool valid = sram_valid(&before);
        int action = choose("SRAM Manager", items, 3,
                            valid ? "64 bytes   Settings checksum OK"
                                  : "Invalid settings. Backup or restore a known good file.",
                            &pos);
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

static void format_sha256(char hash[65], const uint8_t digest[32])
{
    for (unsigned i = 0; i < 32; ++i)
        snprintf(hash + 2 * i, 3, "%02x", digest[i]);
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
    // Unknown ROM CRC, for example a modchip ROM: identify the boot code.
    bool encrypted;
    if (!rev)
        rev = ipl_decode(image, IPL_BYTES, &encrypted);
    free(image);
    format_sha256(hash, digest);
    snprintf(detail, sizeof(detail), "%s    2 MiB    CRC32 %08X\n\nSHA-256\n%.32s\n%s\n\n%s",
             rev ? rev->name : "Unknown ROM", crc, hash, hash + 32, path);
    report(dump ? "IPL backup verified" : "Original IPL", detail);
}

static const IplRevision *pending_ipl;

void *try_default_ipl(void) { return default_ipl(&pending_ipl); }

static void *boot_image(bool assign, bool installed)
{
    bool install = false;
    if (assign && internal_ipl_supported()) {
        static const char *const options[] = {"Keep on SD / MMCE", "Install to Kunai Flash"};
        unsigned pos = 0;
        int choice = choose("Default IPL storage", options, 2,
                            "A flash install boots without the source card.", &pos);
        if (choice < 0)
            return NULL;
        install = choice == 1;
    }
    const Storage *card = select_card(assign ? "Set default IPL" : "Boot IPL", false);
    IplTarget target = {0};
    if (!card || !select_backup(card, target.path, IPL_BYTES))
        return NULL;
    snprintf(target.device, sizeof(target.device), "%s", card->name);
    ui_busy("Checking IPL", target.path);
    LoadedIpl ipl;
    const char *failure = load_ipl(&target, false, &ipl);
    const IplRevision *rev = ipl.revision;
    void *image = ipl.image;
    if (failure) {
        report("IPL import failed", failure);
        return NULL;
    }
    char info[480], hash[65], source[72];
    // Keep the action and checksum visible even for deep directories.
    size_t length = strlen(target.path);
    if (length > 46)
        snprintf(source, sizeof(source), "%s    ...%s", target.device, target.path + length - 43);
    else
        snprintf(source, sizeof(source), "%s    %.46s", target.device, target.path);
    format_sha256(hash, target.digest);
    // NTSC images show the region they will start in.
    char region[40];
    snprintf(region, sizeof(region), "%s", ipl_regions[rev->tv]);
    IplRegion choice = internal_ipl_region();
    bool chosen = choice != REGION_CONSOLE && ipl_has_region(image, IPL_BYTES, rev);
    if (rev->tv == NTSC_TV && choice != REGION_CONSOLE)
        snprintf(region, sizeof(region), "%s",
                 chosen ? ntsc_regions[choice] : "Region set by console");
    const char *action = install  ? "Install to Kunai Flash. Hold Z for the menu."
                         : assign ? "Boot from this card. Hold Z for the menu."
                                  : "RAM boot can change SRAM or leave the screen blank.";
    snprintf(info, sizeof(info),
             "%s    %s    %s\nBoot code verified    CRC32 %08X\n\n"
             "SHA-256\n%.32s\n%s\n\n%s%s%s\n%s",
             rev->name, region, ipl.encrypted ? "Encrypted" : "Decrypted",
             (unsigned)ipl.crc, hash, hash + 32,
             action, assign && installed ? "\nReplaces the installed IPL." : "",
             // The IPL offers to format cards from the other region.
             chosen ? "\nFormatting a card from another region erases its saves." : "", source);
    if (!confirm(install  ? "Install default IPL?"
                 : assign ? "Set as default IPL?"
                          : "Start IPL from RAM?",
                 info)) {
        free(image);
        return NULL;
    }
    if (assign) {
        ui_busy("Saving default IPL", "Keep power on.");
        // Store the original bytes so the saved digest matches at boot.
        if (install && ipl.encrypted)
            ipl_descramble(image, 0, IPL_BYTES);
        const char *error =
            install ? internal_install_ipl(&target, image) : internal_set_ipl(&target);
        free(image);
        refresh_flash();
        message(error ? error : "Default IPL saved. Your DOL assignments are kept as fallback.");
        return NULL;
    }
    if (!(image = bootable_ipl(&ipl))) {
        message("Invalid IPL boot header.");
        return NULL;
    }
    pending_ipl = rev;
    return image;
}

static void *ipl_menu(void)
{
    static const char *const items[] = {"Inspect original IPL", "Backup original IPL",
                                        "Boot IPL once", "Set default IPL",
                                        "Clear default IPL"};
    unsigned pos = 0;
    for (;;) {
        IplTarget target;
        bool active = internal_ipl_target(&target);
        bool installed = active && !strcmp(target.device, IPL_FLASH_DEVICE);
        IplRegion region = internal_ipl_region();
        const char *failed = NULL;
        for (;;) {
            char option[48];
            snprintf(option, sizeof(option), "NTSC region: %s", ntsc_regions[region]);
            ui_page("IPL Manager", "RAM boot is experimental");
            for (unsigned i = 0; i < 5; ++i)
                ui_item(i, i == pos,
                        i < 2    ? CHIP
                        : i == 2 ? PLAY
                                 : CARD,
                        items[i], i == 3 ? (active ? target.device : "Off") : "");
            ui_hint(0, active ? target.path : "No default IPL. Normal DOL boot is active.");
            ui_options(option, "",
                       failed                   ? failed
                       : region == REGION_JAPAN ? "Uses Japanese memory cards"
                                                : "For NTSC 1.0 IPLs");
            ui_controls("Open", "Back", NAV_MOVE);
            u16 keys = ui_wait();
            if (keys & PAD_BUTTON_B)
                return NULL;
            if (keys & PAD_BUTTON_X) {
                IplRegion next = (region + 1) % REGION_COUNT;
                failed = internal_set_ipl_region(next) ? "Could not save the region." : NULL;
                if (!failed)
                    region = next;
                continue;
            }
            pos = ui_move(pos, 5, keys);
            if (keys & PAD_BUTTON_A)
                break;
        }
        if (pos < 2)
            inspect_rom(pos == 1);
        else if (pos == 2 || pos == 3) {
            void *image = boot_image(pos == 3, installed);
            if (image)
                return image;
        } else if (confirm(
                       "Clear default IPL?",
                       installed
                           ? "Delete the installed IPL from Kunai Flash? The source card and "
                             "hotkeys are kept."
                           : "Restore normal DOL boot? The IPL file and all hotkeys are kept.")) {
            const char *error = internal_set_ipl(NULL);
            refresh_flash();
            message(error ? error : "Normal DOL boot restored.");
        }
    }
}

bool prepare_ipl_boot(void)
{
    const IplRevision *rev = pending_ipl;
    if (!rev)
        return false;
    VIDEO_SetBlack(true);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    *(volatile u32 *)0x800000cc = rev->tv == PAL_TV    ? VI_PAL
                                  : rev->tv == MPAL_TV ? VI_MPAL
                                                       : VI_NTSC;
    DCFlushRange((void *)0x800000cc, 4);
    return true;
}

// The boot ROM starts an IPL with video off and the pixel clock at its normal
// rate. The IPL enables video before it selects the clock. Coming from 480p,
// the doubled clock would then shift its line counter by half a line, which
// costs every other field interrupt and shows memory next to the framebuffer.
void ipl_video_off(void)
{
    vu16 *vi = (vu16 *)0xCC002000;
    vi[1] = 2; // Reset
    for (vu32 i = 0; i < 1000; ++i)
        ;
    vi[1] = 0;
    vi[0x6C / 2] = 0; // 27 MHz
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
             "Console type    %08X    Video    %s %u%c\nFlash JEDEC    %06X\nRTC    %s\nRTC bias    "
             "%s\nSRAM    %s\n\nSlot A    %s\nSlot B    %s\nEXI 2    %s",
             (unsigned)SYS_GetConsoleType(), mode, tv == VI_PAL ? 576u : 480u,
             VIDEO_GetScanMode() == VI_PROGRESSIVE ? 'p' : 'i', flash, rtc, bias,
             !ok              ? "Unavailable"
             : sram_valid(&s) ? "Settings checksum OK"
                              : "Invalid settings",
             ids[0], ids[1], ids[2]);
    report("System Information", detail);
}

static void set_colors(int menu, int console)
{
    ui_set_theme(menu);
    ui_set_console(console);
}

static void edit_theme(void)
{
    int saved = ui_theme(), saved_console = ui_console();
    ThemeStyle style = ui_theme_style(saved, saved_console);
    // A custom menu saved before console colors existed: start the console
    // from the menu color.
    if (style == STYLE_CUSTOM && saved_console < 0)
        ui_set_console(saved);
    unsigned row = 0;
    bool shell = true, fine = false;
    for (;;) {
        ui_theme_editor(style, row, shell, fine);
        u16 keys = ui_wait();
        if (keys & PAD_BUTTON_B) {
            set_colors(saved, saved_console);
            return;
        }
        if (keys & PAD_BUTTON_A) {
            const char *error = NULL;
            bool menu_written = false;
            if (saved != ui_theme())
                menu_written = !(error = internal_set_theme(ui_theme()));
            if (!error && saved_console != ui_console())
                error = internal_set_console(ui_console());
            // Keep the pair consistent: undo the menu color if the console failed.
            if (error && menu_written)
                internal_set_theme(saved);
            if (saved != ui_theme() || saved_console != ui_console())
                refresh_flash();
            if (error) {
                set_colors(saved, saved_console);
                message(error);
            }
            return;
        }
        unsigned rows = style == STYLE_ORIGINAL ? 1 : style == STYLE_CUSTOM ? 5 : 2;
        row = ui_move(row, rows, keys);
        int step = keys & PAD_BUTTON_RIGHT ? 1 : keys & PAD_BUTTON_LEFT ? -1 : 0;
        if (keys & PAD_BUTTON_X) {
            set_colors(-1, -1);
            style = STYLE_ORIGINAL;
            row = 0;
        } else if (keys & PAD_BUTTON_Y) {
            fine = style == STYLE_CUSTOM && !fine;
        } else if (step && !row) {
            style = (style + STYLE_COUNT + step) % STYLE_COUNT;
            if (style == STYLE_ORIGINAL) {
                set_colors(-1, -1);
            } else if (style == STYLE_CUSTOM) {
                // Start from the colors shown. The original artwork is closest
                // to the Indigo shell.
                int menu = ui_theme() < 0 ? THEME_SEED : ui_theme();
                set_colors(menu, ui_console() < 0 ? theme_presets[0][0].rgb : ui_console());
            } else if (ui_theme_style(ui_theme(), ui_console()) != style) {
                int rgb = theme_presets[style - STYLE_GAMECUBE][0].rgb;
                set_colors(rgb, rgb);
            }
        } else if (step && style != STYLE_CUSTOM) {
            int i = ui_theme_preset(style, ui_theme());
            i = (i + THEME_PRESETS + step) % THEME_PRESETS;
            int rgb = theme_presets[style - STYLE_GAMECUBE][i].rgb;
            set_colors(rgb, rgb);
        } else if (step && row == 1) {
            shell = !shell;
        } else if (step) {
            int rgb = shell ? ui_console() : ui_theme();
            int shift = 16 - 8 * (row - 2);
            int value = (rgb >> shift) & 255;
            value += step * (fine ? 1 : 16);
            value = value < 0 ? 0 : value > 255 ? 255 : value;
            rgb = (rgb & ~(255 << shift)) | (value << shift);
            if (shell)
                ui_set_console(rgb);
            else
                ui_set_theme(rgb);
        }
    }
}

void *system_tools(void)
{
    static const char *const tools[] = {"IPL Manager", "SRAM Manager", "System Information",
                                        "Hardware", "Theme color"};
    unsigned pos = 0;
    for (;;) {
        int action = choose("System Tools", tools, 5, "Backups use SD or MMCE.", &pos);
        if (action < 0)
            return NULL;
        if (action == 0) {
            void *image = ipl_menu();
            if (image)
                return image;
        } else if (action == 1)
            sram_menu();
        else if (action == 2)
            system_info();
        else if (action == 3)
            hardware_menu();
        else
            edit_theme();
    }
}
