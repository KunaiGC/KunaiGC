// Exercise the real menus with simulated video, controllers and storage.
#include <assert.h>
#include "../source/system_tools.c"
#include "../source/ui.c"

u8 __xfb[640 * 576 * 2], __xfb_back[640 * 576 * 2];
static void *front;
static const u16 *keys;
static bool fail_backup;
static unsigned backup_count, write_count;
static Sram current;
static const Storage card = {.name = "MMCE A"};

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
    assert(title && writing);
    return &card;
}
bool select_backup(const Storage *device, BootPath path, size_t size)
{
    assert(device == &card && size == SRAM_BYTES);
    strcpy(path, "/sram.bin");
    return true;
}
bool read_exact(DISC_INTERFACE *device, const char *path, void *out, size_t size)
{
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
    return (ui_wait() & PAD_BUTTON_START) != 0;
}
void message(const char *detail) { report("KunaiLoader", detail); }

int main(int argc, char **argv)
{
    GXRModeObj mode = {.fbWidth = 640, .xfbHeight = 480};
    ui_init(&mode);
    ui_flash(872, 1792);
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
