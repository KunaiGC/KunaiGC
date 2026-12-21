// Exercise the real menus with simulated video, controllers and storage.
#include <assert.h>
#include "../source/system_tools.c"
#include "../source/ui.c"
u64 gettime(void) { return 1; }
u32 diff_msec(u64 start, u64 end) { return end - start; }
#include "../source/etc/menu_video.h"

GXRModeObj TVPal576ProgScale, TVPal576IntDfScale, TVEurgb60Hz480Prog, TVEurgb60Hz480IntDf;
GXRModeObj TVMpal480IntDf, TVNtsc480Prog, TVNtsc480IntDf;

static void test_video_modes(void)
{
    assert(menu_video_mode(VI_PAL, true, PAD_TRIGGER_Z) == &TVPal576ProgScale);
    assert(menu_video_mode(VI_PAL, false, 0) == &TVPal576IntDfScale);
    assert(menu_video_mode(VI_DEBUG_PAL, true, PAD_TRIGGER_L | PAD_TRIGGER_Z) ==
           &TVPal576IntDfScale);
    assert(menu_video_mode(VI_EURGB60, true, 0) == &TVEurgb60Hz480Prog);
    assert(menu_video_mode(VI_EURGB60, false, 0) == &TVEurgb60Hz480IntDf);
    assert(menu_video_mode(VI_NTSC, true, 0) == &TVNtsc480Prog);
    assert(menu_video_mode(VI_NTSC, true, PAD_TRIGGER_L) == &TVNtsc480IntDf);
    assert(menu_video_mode(VI_NTSC, false, 0) == &TVNtsc480IntDf);
    assert(menu_video_mode(VI_MPAL, true, 0) == &TVNtsc480Prog);
    assert(menu_video_mode(VI_MPAL, false, 0) == &TVMpal480IntDf);
    puts("AV, component, PAL50/60, MPAL, NTSC and interlaced override passed");
}

u8 __xfb[640 * 576 * 2], __xfb_back[640 * 576 * 2];
static void *front;
static const u16 *keys;
static bool fail_backup;
static unsigned backup_count, write_count;
static Sram current;
static const Storage card = {.name = "MMCE A"};
NetState netmon_poll(void) { return NET_OFFLINE; }
bool netmon_online(void) { return false; }
static IplTarget saved_target;
static bool configured, missing, changed, unsupported, invalid_layout, capture_import, scrambled;
static unsigned settings_writes;

// Stand in for a known retail image with a synthetic BS2 header, either in
// the clear or scrambled like a raw ROM dump. The production allowlist and
// rejection of unknown data are tested in system.c.
static uint32_t fixture_bss(void) { return 0x812fffe0u + rom_revision(0x4F319F43)->bs2_size; }
static bool fixture_header(const uint8_t *image)
{
    uint32_t bss = fixture_bss();
    return !memcmp(image + 0x800, (uint8_t[]){bss >> 24, bss >> 16, bss >> 8, bss}, 4);
}
static const IplRevision *fixture_decode(uint8_t *image, size_t size, bool *encrypted)
{
    assert(image && size == IPL_BYTES);
    *encrypted = !fixture_header(image);
    if (*encrypted)
        ipl_descramble(image, 0, size);
    if (unsupported || !fixture_header(image)) {
        if (*encrypted)
            ipl_descramble(image, 0, size);
        *encrypted = false;
        return NULL;
    }
    return rom_revision(0x4F319F43);
}
#define ipl_decode fixture_decode
#include "../source/etc/ipl_boot.c"
#undef ipl_decode

// Host test uses OpenSSL's SHA-256. The console links libsodium.
extern unsigned char *SHA256(const unsigned char *, size_t, unsigned char *);
int crypto_hash_sha256(unsigned char *out, const unsigned char *in, unsigned long long size)
{
    return SHA256(in, size, out) == out ? 0 : -1;
}

const Storage *card_named(const char *name) { return !strcmp(name, card.name) ? &card : NULL; }
void *allocate_dol(uint64_t size) { return malloc(size); }
static int stored_rgb = -1;
static bool theme_error, console_error;
static unsigned theme_writes, console_writes;
static int stored_console = -1;
const char *internal_set_console(int rgb)
{
    ++console_writes;
    if (console_error)
        return "Write failed";
    stored_console = rgb;
    return NULL;
}
const char *internal_set_theme(int rgb)
{
    ++theme_writes;
    if (theme_error)
        return "Write failed";
    stored_rgb = rgb;
    return NULL;
}
static void test_theme_editor(void)
{
    assert(ui_theme() == -1 && ui_console() == -1);
    assert(ui_theme_style(-1, -1) == STYLE_ORIGINAL);
    // Previewing a preset and cancelling keeps the original colors.
    keys = (u16[]){PAD_BUTTON_RIGHT, PAD_BUTTON_B, 0};
    edit_theme();
    assert(!*keys && ui_theme() == -1 && ui_console() == -1 && !theme_writes && !console_writes);
    // A preset shell sets the console and the menu: Indigo, then Jet Black.
    keys = (u16[]){PAD_BUTTON_RIGHT, PAD_BUTTON_DOWN, PAD_BUTTON_RIGHT, PAD_BUTTON_A, 0};
    edit_theme();
    assert(!*keys && stored_rgb == 0x202022 && stored_console == 0x202022);
    assert(ui_theme() == 0x202022 && ui_console() == 0x202022);
    assert(theme_writes == 1 && console_writes == 1);
    assert(ui_theme_style(stored_rgb, stored_console) == STYLE_GAMECUBE);
    // A saved preset reopens in its style. Aftermarket wraps to its last shell.
    keys = (u16[]){PAD_BUTTON_RIGHT, PAD_BUTTON_DOWN, PAD_BUTTON_LEFT, PAD_BUTTON_A, 0};
    edit_theme();
    assert(!*keys && stored_rgb == 0xc6f25a && stored_console == 0xc6f25a);
    assert(theme_writes == 2 && console_writes == 2);
    assert(ui_theme_style(stored_rgb, stored_console) == STYLE_AFTERMARKET);
    // Custom starts from the preset. The console color is edited first.
    keys = (u16[]){PAD_BUTTON_RIGHT, PAD_BUTTON_DOWN, PAD_BUTTON_DOWN, PAD_BUTTON_Y,
                   PAD_BUTTON_LEFT,  PAD_BUTTON_A,    0};
    edit_theme();
    assert(!*keys && stored_console == 0xc5f25a && stored_rgb == 0xc6f25a);
    assert(theme_writes == 2 && console_writes == 3);
    assert(ui_theme_style(stored_rgb, stored_console) == STYLE_CUSTOM);
    // Switch the bars to the menu color.
    keys = (u16[]){PAD_BUTTON_DOWN, PAD_BUTTON_RIGHT, PAD_BUTTON_DOWN, PAD_BUTTON_DOWN,
                   PAD_BUTTON_RIGHT, PAD_BUTTON_A, 0};
    edit_theme();
    assert(!*keys && stored_rgb == 0xc6ff5a && stored_console == 0xc5f25a);
    assert(theme_writes == 3 && console_writes == 3);
    keys = (u16[]){PAD_BUTTON_X, PAD_BUTTON_B, 0};
    edit_theme();
    assert(!*keys && ui_theme() == 0xc6ff5a && ui_console() == 0xc5f25a && theme_writes == 3);
    theme_error = true;
    keys = (u16[]){PAD_BUTTON_LEFT, PAD_BUTTON_A, PAD_BUTTON_B, 0};
    edit_theme();
    assert(!*keys && ui_theme() == 0xc6ff5a && ui_console() == 0xc5f25a);
    assert(theme_writes == 4 && console_writes == 3);
    theme_error = false;
    // A failed console write restores the menu file as well.
    console_error = true;
    keys = (u16[]){PAD_BUTTON_LEFT, PAD_BUTTON_A, PAD_BUTTON_B, 0};
    edit_theme();
    assert(!*keys && ui_theme() == 0xc6ff5a && ui_console() == 0xc5f25a);
    assert(stored_rgb == 0xc6ff5a && theme_writes == 6 && console_writes == 4);
    console_error = false;
    keys = (u16[]){PAD_BUTTON_X, PAD_BUTTON_A, 0};
    edit_theme();
    assert(!*keys && stored_rgb == -1 && stored_console == -1 && ui_console() == -1);
    assert(theme_writes == 7 && console_writes == 5);
    keys = (u16[]){PAD_BUTTON_A, 0};
    edit_theme();
    assert(!*keys && theme_writes == 7 && console_writes == 5);
    // From the original colors, Custom starts at the seed menu and Indigo shell.
    keys = (u16[]){PAD_BUTTON_LEFT, PAD_BUTTON_A, 0};
    edit_theme();
    assert(!*keys && stored_rgb == THEME_SEED && stored_console == 0x4f3f8f);
    assert(theme_writes == 8 && console_writes == 6);
    // A menu color saved without a console color opens as Custom.
    ui_set_theme(0x123456);
    ui_set_console(-1);
    keys = (u16[]){PAD_BUTTON_B, 0};
    edit_theme();
    assert(!*keys && ui_theme() == 0x123456 && ui_console() == -1 && console_writes == 6);
    keys = (u16[]){PAD_BUTTON_A, 0};
    edit_theme();
    assert(!*keys && stored_console == 0x123456 && console_writes == 7 && theme_writes == 8);
    keys = (u16[]){PAD_BUTTON_X, PAD_BUTTON_A, 0};
    edit_theme();
    assert(!*keys && ui_theme() == -1 && ui_console() == -1);
    puts("Theme presets, derived menus, custom console and menu, save, rollback and reset passed");
}

bool internal_ipl_target(IplTarget *target)
{
    *target = saved_target;
    return configured;
}
const char *internal_set_ipl(const IplTarget *target)
{
    ++settings_writes;
    configured = target != NULL;
    if (target)
        saved_target = *target;
    return NULL;
}
static IplRegion region;
static bool region_error;
IplRegion internal_ipl_region(void) { return region; }
const char *internal_set_ipl_region(IplRegion value)
{
    if (region_error)
        return "Write failed";
    region = value;
    return NULL;
}
static bool large;
static uint8_t installed_image[IPL_BYTES];
bool internal_ipl_supported(void) { return large; }
const char *internal_install_ipl(const IplTarget *target, const void *image)
{
    assert(large);
    internal_set_ipl(target);
    strcpy(saved_target.device, IPL_FLASH_DEVICE);
    memcpy(installed_image, image, IPL_BYTES);
    return NULL;
}
bool internal_read_ipl(const IplTarget *target, void *image)
{
    assert(!strcmp(target->device, IPL_FLASH_DEVICE));
    memcpy(image, installed_image, IPL_BYTES);
    return true;
}
void refresh_flash(void) {}
bool read_ipl(uint8_t *image)
{
    (void)image;
    return false;
}

void VIDEO_SetNextFramebuffer(void *fb) { front = fb; }
void *VIDEO_GetCurrentFramebuffer(void) { return front; }
void VIDEO_Flush(void) {}
void VIDEO_WaitVSync(void) {}
u32 PAD_ScanPads(void) { return 1; }
u32 PAD_ButtonsDown(s32 port)
{
    if (port)
        return 0;
    assert(*keys);
    return *keys++;
}
bool read_sram(Sram *out)
{
    *out = current;
    return true;
}
bool write_sram(const Sram *before, const Sram *after)
{
    assert(!fail_backup && backup_count && !memcmp(before, &current, sizeof(current)));
    assert(sram_valid(after));
    current = *after;
    ++write_count;
    return true;
}
const Storage *select_card(const char *title, bool writing)
{
    assert(title);
    (void)writing;
    return &card;
}
bool select_backup(const Storage *device, BootPath path, size_t size)
{
    assert(device == &card && (size == SRAM_BYTES || size == IPL_BYTES));
    strcpy(path, size == IPL_BYTES ? "/ipl/pal.bin" : "/sram.bin");
    return true;
}
bool read_exact(DISC_INTERFACE *device, const char *path, void *out, size_t size)
{
    if (size == IPL_BYTES) {
        assert(!strcmp(path, "/ipl/pal.bin"));
        if (missing)
            return false;
        uint8_t *image = out;
        memset(image, 0, size);
        uint32_t bss = fixture_bss();
        for (int i = 0; i < 4; ++i)
            image[0x800 + i] = bss >> (24 - 8 * i);
        if (invalid_layout)
            image[0x804] = 0xff;
        image[size - 1] = changed;
        if (scrambled)
            ipl_descramble(image, 0, size);
        return true;
    }
    assert(!device && !strcmp(path, "/sram.bin") && size == SRAM_BYTES);
    Sram saved = {0};
    sram_checksum(&saved);
    memcpy(out, &saved, sizeof(saved));
    return true;
}
const char *save_verified(DISC_INTERFACE *reader, DISC_INTERFACE *writer, const char *path,
                          const void *data, size_t size)
{
    assert(!reader && !writer && size == SRAM_BYTES && !memcmp(data, &current, size));
    assert(sram_backup_valid(path, &current));
    ++backup_count;
    return fail_backup ? "Backup failed" : NULL;
}
bool confirm(const char *title, const char *detail)
{
    ui_message(title, detail);
    ui_controls("START   Confirm", "Cancel", NAV_CONFIRM);
    bool accepted = (ui_wait() & PAD_BUTTON_START) != 0;
    if (!strcmp(title, "Install default IPL?")) {
        assert(strstr(detail, "PAL 1.0") && strstr(detail, "Europe / Australia"));
        assert(strstr(detail, "Boot code verified") && strstr(detail, "CRC32"));
        assert(strstr(detail, "SHA-256") && strstr(detail, "/ipl/pal.bin"));
        assert(strstr(detail, scrambled ? "Encrypted" : "Decrypted"));
        if (capture_import) {
            FILE *f = fopen("build/gui-ipl-import.yuv", "wb");
            assert(f && fwrite(front, 1, 480 * STRIDE, f) == 480 * STRIDE);
            fclose(f);
        }
    }
    return accepted;
}
void message(const char *detail) { report("KunaiLoader", detail); }

int main(int argc, char **argv)
{
    capture_import = argc == 2 && !strcmp(argv[1], "--capture");
    test_video_modes();
    GXRModeObj mode = {.fbWidth = 640, .xfbHeight = 480};
    ui_init(&mode);
    test_theme_editor();
    ui_flash(872, 1792);
    // X cycles the NTSC region. A failed write keeps the old one.
    keys = (u16[]){PAD_BUTTON_X, PAD_BUTTON_B, 0};
    assert(!ipl_menu() && !*keys && region == REGION_USA);
    region_error = true;
    keys = (u16[]){PAD_BUTTON_X, PAD_BUTTON_B, 0};
    assert(!ipl_menu() && !*keys && region == REGION_USA);
    region_error = false;
    keys = (u16[]){PAD_BUTTON_X, PAD_BUTTON_B, 0};
    assert(!ipl_menu() && !*keys && region == REGION_JAPAN);
    if (capture_import) {
        FILE *f = fopen("build/gui-ipl-region.yuv", "wb");
        assert(f && fwrite(front, 1, 480 * STRIDE, f) == 480 * STRIDE);
        fclose(f);
    }
    keys = (u16[]){PAD_BUTTON_X, PAD_BUTTON_B, 0};
    assert(!ipl_menu() && !*keys && region == REGION_CONSOLE);
    keys = (u16[]){PAD_BUTTON_UP, PAD_BUTTON_UP, PAD_BUTTON_A, PAD_BUTTON_B, PAD_BUTTON_B, 0};
    assert(!ipl_menu() && !*keys && !configured && !settings_writes);
    keys = (u16[]){PAD_BUTTON_UP,
                   PAD_BUTTON_UP,
                   PAD_BUTTON_A,
                   PAD_BUTTON_START,
                   PAD_BUTTON_B,
                   PAD_BUTTON_B,
                   0};
    assert(!ipl_menu() && !*keys && configured && settings_writes == 1 && !pending_ipl);
    BootPath app;
    assert(!strcmp(preview_ipl(app), card.name) && !strcmp(app, "IPL PAL 1.0"));
    void *image = try_default_ipl();
    assert(image && pending_ipl && pending_ipl->tv == PAL_TV);
    free(image);
    changed = true;
    assert(!try_default_ipl() && !pending_ipl && !preview_ipl(app));
    changed = false;
    missing = true;
    assert(!try_default_ipl() && !pending_ipl);
    LoadedIpl loaded;
    IplTarget source = saved_target;
    assert(strstr(load_ipl(&source, false, &loaded), "Cannot read"));
    assert(!loaded.image && !loaded.revision);
    missing = false;
    invalid_layout = true;
    assert(strstr(load_ipl(&source, false, &loaded), "memory layout"));
    assert(!loaded.image && !loaded.revision);
    invalid_layout = false;
    unsupported = true;
    assert(strstr(load_ipl(&source, false, &loaded), "Unknown or damaged"));
    assert(!loaded.image && !loaded.revision);
    scrambled = true;
    assert(strstr(load_ipl(&source, false, &loaded), "Unknown or damaged"));
    unsupported = false;
    // A raw ROM dump is descrambled, but its checksums describe the file.
    uint8_t *file = malloc(IPL_BYTES);
    assert(file && read_exact(NULL, "/ipl/pal.bin", file, IPL_BYTES));
    assert(!load_ipl(&source, false, &loaded) && loaded.encrypted && loaded.revision);
    assert(fixture_header(loaded.image) && loaded.crc == crc32(0, file, IPL_BYTES));
    free(loaded.image);
    scrambled = false;
    assert(!load_ipl(&source, false, &loaded) && !loaded.encrypted);
    assert(loaded.crc != crc32(0, file, IPL_BYTES));
    free(loaded.image);
    unsupported = true;
    keys = (u16[]){PAD_BUTTON_UP, PAD_BUTTON_UP, PAD_BUTTON_A, PAD_BUTTON_B, PAD_BUTTON_B, 0};
    assert(!ipl_menu() && !*keys && settings_writes == 1);
    assert(!try_default_ipl() && !pending_ipl);
    unsupported = false;
    large = true;
    ui_flash(13152, 16128);
    keys = (u16[]){PAD_BUTTON_UP, PAD_BUTTON_UP, PAD_BUTTON_A, PAD_BUTTON_DOWN,
                   PAD_BUTTON_A,  PAD_BUTTON_B,  PAD_BUTTON_B, 0};
    assert(!ipl_menu() && !*keys && settings_writes == 1);
    keys = (u16[]){PAD_BUTTON_UP,   PAD_BUTTON_UP, PAD_BUTTON_A,
                   PAD_BUTTON_DOWN, PAD_BUTTON_A,  PAD_BUTTON_START,
                   PAD_BUTTON_B,    PAD_BUTTON_B,  0};
    assert(!ipl_menu() && !*keys && settings_writes == 2);
    if (argc == 2 && !strcmp(argv[1], "--capture")) {
        FILE *f = fopen("build/gui-ipl.yuv", "wb");
        assert(f && fwrite(front, 1, 480 * STRIDE, f) == 480 * STRIDE);
        fclose(f);
    }
    missing = true;
    assert(!strcmp(preview_ipl(app), IPL_FLASH_DEVICE));
    image = try_default_ipl();
    assert(image && pending_ipl && pending_ipl->tv == PAL_TV);
    free(image);
    installed_image[0] ^= 1;
    assert(!try_default_ipl() && !pending_ipl && !preview_ipl(app));
    missing = false;
    keys = (u16[]){PAD_BUTTON_UP, PAD_BUTTON_A, PAD_BUTTON_START, PAD_BUTTON_B, PAD_BUTTON_B, 0};
    assert(!ipl_menu() && !*keys && !configured && settings_writes == 3 && !try_default_ipl());
    // Kunai Flash keeps the original encrypted bytes and decrypts them at boot.
    scrambled = true;
    keys = (u16[]){PAD_BUTTON_UP,   PAD_BUTTON_UP, PAD_BUTTON_A,
                   PAD_BUTTON_DOWN, PAD_BUTTON_A,  PAD_BUTTON_START,
                   PAD_BUTTON_B,    PAD_BUTTON_B,  0};
    assert(!ipl_menu() && !*keys && configured && settings_writes == 4);
    assert(!memcmp(installed_image, file, IPL_BYTES));
    assert(!strcmp(preview_ipl(app), IPL_FLASH_DEVICE) && !strcmp(app, "IPL PAL 1.0"));
    image = try_default_ipl();
    assert(image && pending_ipl && fixture_header(image));
    free(image);
    keys = (u16[]){PAD_BUTTON_UP, PAD_BUTTON_UP, PAD_BUTTON_UP, PAD_BUTTON_A, PAD_BUTTON_START, 0};
    image = ipl_menu();
    assert(image && !*keys && pending_ipl && fixture_header(image));
    free(image);
    scrambled = false;
    free(file);
    puts("Default IPL selection, cancellation, digest mismatch, missing media, encrypted dumps and "
         "clearing passed");
    current.bytes[19] = 5;
    sram_checksum(&current);
    keys = (u16[]){PAD_BUTTON_RIGHT, PAD_BUTTON_B, 0};
    edit_sram(&current);
    assert(!*keys && !backup_count && !write_count);
    if (argc == 2 && !strcmp(argv[1], "--capture")) {
        FILE *f = fopen("build/gui-sram.yuv", "wb");
        assert(f && fwrite(front, 1, 480 * STRIDE, f) == 480 * STRIDE);
        fclose(f);
    }
    keys = (u16[]){PAD_BUTTON_RIGHT, PAD_BUTTON_X, PAD_BUTTON_B, 0};
    edit_sram(&current);
    assert(!*keys && !backup_count && !write_count);
    fail_backup = true;
    keys = (u16[]){PAD_BUTTON_RIGHT, PAD_BUTTON_X, PAD_BUTTON_START, PAD_BUTTON_B, 0};
    edit_sram(&current);
    assert(!*keys && backup_count == 1 && !write_count);
    fail_backup = false;
    keys = (u16[]){PAD_BUTTON_DOWN,  PAD_BUTTON_DOWN, PAD_BUTTON_A,
                   PAD_BUTTON_RIGHT, PAD_BUTTON_X,    PAD_BUTTON_START,
                   PAD_BUTTON_B,     PAD_BUTTON_B,    0};
    sram_menu();
    assert(!*keys && backup_count == 2 && write_count == 1 && current.bytes[18] == 1);
    keys = (u16[]){PAD_BUTTON_DOWN, PAD_BUTTON_A, PAD_BUTTON_START, PAD_BUTTON_B, PAD_BUTTON_B, 0};
    sram_menu();
    assert(!*keys && backup_count == 3 && write_count == 2 && current.bytes[18] == 0);
    puts("SRAM menu cancel, backup failure, confirmed edit and restore passed");
}
