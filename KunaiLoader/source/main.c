#include "system_tools.h"
#include "ui.h"
#include "etc/menu_video.h"
#include <stdio.h>
#include <stdlib.h>
#include <sdcard/gcsd.h>
#include <string.h>
#include <ogc/system.h>
#include <ogc/machine/processor.h>
#include "etc/internal.h"
#include "etc/update.h"
#include "etc/drive.h"
#include "etc/gecko.h"
#include "etc/netmon.h"
#include "etc/stub.h"
#include "packages/catalog.h"
#include "kunaigc/kunaigc.h"

#define STUB_ADDR 0x80001000
#define STUB_STACK 0x80003000

// libogc2 runs a routine in real mode and returns to the caller with
// translation enabled by the routine itself.
extern void __realmode(void (*routine)(void));
extern void bs1_mmu(void);

// Override libogc2's weak arena pointers. A previous loader may have left
// low-memory arena bounds that overlap our high-memory image or framebuffer.
extern u8 __xfb[], __Arena1Lo[], __Arena1Hi[];
void *__myArena1Lo = __Arena1Lo;
void *__myArena1Hi = __Arena1Hi;

static const u16 buttons_for_key[KEY_COUNT] = {
    [KEY_START] = PAD_BUTTON_START,
    [KEY_A] = PAD_BUTTON_A,   [KEY_B] = PAD_BUTTON_B,       [KEY_X] = PAD_BUTTON_X,
    [KEY_Y] = PAD_BUTTON_Y,   [KEY_LEFT] = PAD_BUTTON_LEFT, [KEY_RIGHT] = PAD_BUTTON_RIGHT,
    [KEY_UP] = PAD_BUTTON_UP,
};

void hardware_menu(void)
{
    static const char *names[] = {"Deactivate KunaiGC", "Reactivate KunaiGC", "Enable passthrough",
                                  "Disable passthrough", "Disc drive debug mode at boot"};
    enum { DRIVE = 4, ROWS };
    unsigned pos = 0;
    bool passthrough = false, debug = internal_drive_debug();
    char flash[32];
    snprintf(flash, sizeof(flash), "Flash %06X", kunai_get_jedecID());
    const char *status = "Passthrough reserves EXI channel 0 until you leave this screen.";
    for (;;) {
        ui_page("Hardware", flash);
        for (unsigned i = 0; i < ROWS; i++)
            ui_item(i, pos == i, CHIP, names[i], i < DRIVE ? "" : debug ? "On" : "Off");
        ui_hint(0, status);
        ui_controls(pos == DRIVE ? "Change" : "Apply", "Back", NAV_MOVE);
        u16 keys = ui_wait();
        if (keys & PAD_BUTTON_B) {
            if (passthrough)
                kunai_disable_passthrough();
            return;
        }
        pos = ui_move(pos, ROWS, keys);
        if (!(keys & PAD_BUTTON_A))
            continue;
        if (passthrough) {
            passthrough = false;
            if (!kunai_disable_passthrough()) {
                status = "Could not release passthrough.";
                continue;
            }
        }
        switch (pos) {
        case 0:
            status = kunai_disable() ? "KunaiGC deactivated." : "EXI command failed.";
            break;
        case 1:
            status = kunai_reenable() ? "KunaiGC reactivated." : "EXI command failed.";
            break;
        case 2:
            passthrough = kunai_enable_passthrough();
            status = passthrough ? "Passthrough enabled." : "EXI command failed.";
            break;
        case 3:
            status = "Passthrough disabled.";
            break;
        case DRIVE:
            status = internal_set_drive_debug(!debug);
            if (!status) {
                debug = !debug;
                status = debug ? "Saved. The drive starts in debug mode from the next boot."
                               : "Saved. The drive is left alone from the next boot.";
            }
            break;
        }
    }
}

static void *draw_menu(void)
{
    unsigned cursor = 0;
    BootPath app;
    const char *device;
    bool refresh = true;
    netmon_start();
    for (;;) {
        if (refresh) {
            ui_busy("KunaiLoader", "Checking boot devices...");
            device = boot_preview(app);
            refresh = false;
        }
        ui_home(cursor, app, device);
        u16 keys = ui_wait();
        if (keys & PAD_BUTTON_B)
            return NULL;
        cursor = ui_move(cursor, HOME_ITEMS, keys);
        if (!(keys & PAD_BUTTON_A))
            continue;
        void *payload = NULL;
        switch (cursor) {
        case 0:
            payload = launch_menu();
            break;
        case 1:
            payload = package_browser();
            break;
        case 2:
            hotkey_menu();
            break;
        case 3:
            flash_manager();
            break;
        case 4:
            payload = system_tools();
            break;
        }
        if (payload)
            return payload;
        refresh = true;
    }
}

// get_io_gcsd*() starts libogc2's exclusive MMCE driver automatically.
// Use the SD-only interfaces so the memory card remains available.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
static void *find_key(unsigned key)
{
    void *dol = internal_boot(key);
    if (!dol)
        dol = load_boot(&__io_gcsdb, key);
    if (!dol)
        dol = load_boot(&mmce_b, key);
    if (!dol)
        dol = load_boot(&__io_gcsda, key);
    if (!dol)
        dol = load_boot(&mmce_a, key);
    if (!dol)
        dol = load_boot(&__io_gcsd2, key);
    return dol;
}

static void *find_payload(u16 buttons)
{
    unsigned key = KEY_DEFAULT;
    for (unsigned i = 1; i < KEY_COUNT; ++i) {
        if (buttons & buttons_for_key[i]) {
            key = i;
            break;
        }
    }
    void *dol = key == KEY_DEFAULT ? try_default_ipl() : NULL;
    if (!dol)
        dol = find_key(key);
    // Without a START DOL, START boots the default DOL and skips the IPL.
    if (!dol && key == KEY_START)
        dol = find_key(KEY_DEFAULT);
    return dol;
}

#pragma GCC diagnostic pop

int main(void)
{
    capture_update();
    bool debug = internal_drive_debug();
    if (debug)
        drive_reset(); // Starts up while the video is configured
    VIDEO_Init();
    PAD_Init();
    // Controller initialization is asynchronous. Give held shortcuts a
    // short detection window without waiting forever on an empty port.
    u16 buttons = 0;
    for (int frame = 0; frame < 5 && !buttons; ++frame) {
        VIDEO_WaitVSync();
        buttons = ui_held();
    }
    unsigned tv = VIDEO_GetPreferredMode(NULL)->viTVMode >> 2;
    GXRModeObj *rmode = menu_video_mode(tv, VIDEO_HaveComponentCable(), buttons);
    VIDEO_Configure(rmode);
    VIDEO_ClearFrameBuffer(rmode, __xfb, COLOR_BLACK);
    VIDEO_SetNextFramebuffer(__xfb);
    VIDEO_SetBlack(false);
    VIDEO_Flush();
    // A scan-mode change may need a second retrace to latch.
    VIDEO_WaitVSync();
    if (VIDEO_GetCurrentFramebuffer() != __xfb)
        VIDEO_WaitVSync();

    ui_init(rmode);
    kunai_disable();
    if (debug)
        drive_debug();
    void *dol = NULL;
    for (;;) {
        netmon_settle();
        dol = gecko_boot(&buttons);
        if (dol)
            break;
        if (buttons & PAD_TRIGGER_Z) {
            refresh_flash();
            dol = draw_menu();
            kunai_disable();
            buttons = 0;
            ui_busy("Starting homebrew", "Loading DOL...");
            // Avoid carrying the menu's A/B press into the next application.
            for (int i = 0; i < 30 && (ui_held() & (PAD_BUTTON_A | PAD_BUTTON_B)); ++i)
                VIDEO_WaitVSync();
        }
        if (!dol)
            dol = find_payload(buttons);
        if (dol)
            break;
        refresh_flash();
        ui_message("No bootable DOL found",
                   "Check your card or boot assignment.\nDefault path: /KUNAIGC/ipl.dol");
        ui_controls("Retry", "", NAV_MENU);
        netmon_start();
        u16 keys;
        do {
            keys = ui_wait();
        } while (!(keys & (PAD_BUTTON_A | PAD_TRIGGER_Z)));
        buttons = keys & PAD_TRIGGER_Z ? PAD_TRIGGER_Z : buttons;
    }
    while (ui_held() & PAD_BUTTON_DOWN)
        VIDEO_WaitVSync();

    // Do not hand over while the adapter is being started.
    netmon_settle();
    bool bs2 = prepare_ipl_boot();
    memcpy((void *)STUB_ADDR, stub, stub_size);
    DCFlushRange((void *)STUB_ADDR, stub_size);
    ICInvalidateRange((void *)STUB_ADDR, stub_size);
    SYS_ResetSystem(SYS_SHUTDOWN, 0, false);
    if (bs2) {
        // BS2 relies on the boot ROM's MMU setup, see etc/bs1_mmu.S. The
        // switch runs in real mode, so no interrupt may arrive meanwhile.
        u32 level;
        _CPU_ISR_Disable(level);
        (void)level;
        ipl_video_off();
        __realmode(bs1_mmu);
    }
    SYS_SwitchFiberEx((uintptr_t)dol, 0, 0, 0, STUB_ADDR, STUB_STACK);
    return 0;
}
