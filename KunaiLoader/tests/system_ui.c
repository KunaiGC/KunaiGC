// Exercise the real menus with simulated video, controllers and storage.
#include <assert.h>
#include "../source/system_tools.c"
#include "../source/ui.c"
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
static IplTarget saved_target;
static bool configured, missing, changed, unsupported, invalid_layout, capture_import;
static unsigned settings_writes;

// Stand in for a known retail image with a synthetic BS2 header. The
// production allowlist and rejection of unknown data are tested in system.c.
static const IplRevision *fixture_revision(const uint8_t *image, size_t size)
{
    assert(image && size == IPL_BYTES);
    return unsupported ? NULL : rom_revision(0x4F319F43);
}
#define ipl_revision fixture_revision
#include "../source/etc/ipl_boot.c"
#undef ipl_revision

// Host test uses OpenSSL's SHA-256. The console links libsodium.
extern unsigned char *SHA256(const unsigned char *, size_t, unsigned char *);
int crypto_hash_sha256(unsigned char *out, const unsigned char *in, unsigned long long size)
{
    return SHA256(in, size, out) == out ? 0 : -1;
}

const Storage *card_named(const char *name) { return !strcmp(name, card.name) ? &card : NULL; }
void *allocate_dol(uint64_t size) { return malloc(size); }
static int stored_rgb = -1;
static bool theme_error;
static unsigned theme_writes;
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
    assert(ui_theme() == -1);
    keys = (u16[]){PAD_BUTTON_RIGHT, PAD_BUTTON_B, 0};
    edit_theme();
    assert(!*keys && ui_theme() == -1 && !theme_writes);
    keys = (u16[]){PAD_BUTTON_RIGHT, PAD_BUTTON_DOWN,  PAD_BUTTON_Y, PAD_BUTTON_LEFT,
                   PAD_BUTTON_DOWN,  PAD_BUTTON_RIGHT, PAD_BUTTON_A, 0};
    edit_theme();
    assert(!*keys && stored_rgb == THEME_SEED + 0x100000 - 0x100 + 1);
    assert(ui_theme() == stored_rgb && theme_writes == 1);
    keys = (u16[]){PAD_BUTTON_X, PAD_BUTTON_B, 0};
    edit_theme();
    assert(!*keys && ui_theme() == stored_rgb && theme_writes == 1);
    theme_error = true;
    keys = (u16[]){PAD_BUTTON_LEFT, PAD_BUTTON_A, PAD_BUTTON_B, 0};
    edit_theme();
    assert(!*keys && ui_theme() == stored_rgb && theme_writes == 2);
    theme_error = false;
    keys = (u16[]){PAD_BUTTON_X, PAD_BUTTON_A, 0};
    edit_theme();
    assert(!*keys && ui_theme() == -1 && stored_rgb == -1 && theme_writes == 3);
    keys = (u16[]){PAD_BUTTON_A, 0};
    edit_theme();
    assert(!*keys && theme_writes == 3);
    puts("Theme preview, fine adjustment, save, rollback and reset passed");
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
        uint32_t bss = 0x812fffe0u + rom_revision(0x4F319F43)->bs2_size;
        for (int i = 0; i < 4; ++i)
            image[0x800 + i] = bss >> (24 - 8 * i);
        if (invalid_layout)
            image[0x804] = 0xff;
        image[size - 1] = changed;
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
    const IplRevision *revision;
    IplTarget source = saved_target;
    assert(strstr(load_plain_ipl(&source, false, &revision, &image), "Cannot read"));
    assert(!image && !revision);
    missing = false;
    invalid_layout = true;
    assert(strstr(load_plain_ipl(&source, false, &revision, &image), "memory layout"));
    assert(!image && !revision);
    invalid_layout = false;
    unsupported = true;
    assert(strstr(load_plain_ipl(&source, false, &revision, &image), "Unknown or damaged"));
    assert(!image && !revision);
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
    puts("Default IPL selection, cancellation, digest mismatch, missing media and clearing passed");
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
