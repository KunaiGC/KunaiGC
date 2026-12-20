#include "ui.h"
#include "etc/dol.h"
#include <stdio.h>
#include <stdlib.h>
#include <sdcard/gcsd.h>
#include <string.h>
#include <unistd.h>
#include <ogc/usbgecko.h>
#include <ogc/system.h>
#include "etc/ffshim.h"
#include "etc/stub.h"
#include "packages/catalog.h"
#include "kunaigc/kunaigc.h"

#define STUB_ADDR 0x80001000
#define STUB_STACK 0x80003000

// Override libogc2's weak arena pointers. A previous loader may have left
// low-memory arena bounds that overlap our high-memory image or framebuffer.
extern u8 __xfb[], __Arena1Lo[], __Arena1Hi[];
void *__myArena1Lo = __Arena1Lo;
void *__myArena1Hi = __Arena1Hi;

static const u16 buttons_for_key[KEY_COUNT] = {
    [KEY_A] = PAD_BUTTON_A,   [KEY_B] = PAD_BUTTON_B,       [KEY_X] = PAD_BUTTON_X,
    [KEY_Y] = PAD_BUTTON_Y,   [KEY_LEFT] = PAD_BUTTON_LEFT, [KEY_RIGHT] = PAD_BUTTON_RIGHT,
    [KEY_UP] = PAD_BUTTON_UP,
};

#define PC_READY 0x80
#define PC_OK 0x81
#define GC_READY 0x88
#define GC_OK 0x89

static void *load_usb(int channel)
{
    if (!usb_isgeckoalive(channel))
        return NULL;
    usb_flush(channel);
    u8 data = GC_READY;
    if (usb_sendbuffer_safe(channel, &data, 1) != 1)
        return NULL;
    do {
        if (usb_recvbuffer_safe(channel, &data, 1) != 1)
            return NULL;
    } while (data != PC_READY && data != PC_OK);
    if (data == PC_READY) {
        usleep(100000);
        data = GC_OK;
        if (usb_sendbuffer_safe(channel, &data, 1) != 1)
            return NULL;
    }
    u32 size;
    if (usb_recvbuffer_safe(channel, &size, sizeof(size)) != sizeof(size))
        return NULL;
    size = __builtin_bswap32(size);
    u8 *payload = allocate_dol(size);
    if (!payload)
        return NULL;
    for (u32 offset = 0; offset < size;) {
        int chunk = MIN(size - offset, 0xF7D8u);
        if (usb_recvbuffer_safe(channel, payload + offset, chunk) != chunk) {
            free(payload);
            return NULL;
        }
        offset += chunk;
    }
    if (!valid_boot_header(payload, size)) {
        free(payload);
        return NULL;
    }
    return payload;
}

static void hardware_menu(void)
{
    static const char *names[] = {"Deactivate KunaiGC", "Reactivate KunaiGC", "Enable passthrough",
                                  "Disable passthrough"};
    unsigned pos = 0;
    bool passthrough = false;
    char flash[32];
    snprintf(flash, sizeof(flash), "Flash %06X", kunai_get_jedecID());
    const char *status = "Passthrough reserves EXI channel 0 until you leave this screen.";
    for (;;) {
        ui_page("Hardware", flash);
        for (unsigned i = 0; i < 4; i++)
            ui_item(i, pos == i, CHIP, names[i], "");
        ui_hint(0, status);
        ui_controls("Apply", "Back", "Up / Down   Move");
        u16 keys = ui_wait();
        if (keys & PAD_BUTTON_B) {
            if (passthrough)
                kunai_disable_passthrough();
            return;
        }
        pos = ui_move(pos, 4, keys);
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
        }
    }
}

static void *draw_menu(void)
{
    unsigned cursor = 0;
    BootPath app;
    const char *device;
    bool refresh = true;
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
            hardware_menu();
            break;
        }
        if (payload)
            return payload;
        refresh = true;
    }
}

static void *load_swiss(void)
{
    void *payload = NULL;
    if (!mount_flash())
        return NULL;
    if (lfs_file_open(&lfs, &lfs_file, "swiss.dol", LFS_O_RDONLY) == 0) {
        lfs_soff_t size = lfs_file_size(&lfs, &lfs_file);
        if (size > 0)
            payload = allocate_dol(size);
        if (payload && (lfs_file_read(&lfs, &lfs_file, payload, size) != size ||
                        !valid_boot_header(payload, size))) {
            free(payload);
            payload = NULL;
        }
        lfs_file_close(&lfs, &lfs_file);
    }
    lfs_unmount(&lfs);
    return payload;
}

// get_io_gcsd*() starts libogc2's exclusive MMCE driver automatically.
// Use the SD-only interfaces so the memory card remains available.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
static void *find_payload(u16 buttons)
{
    unsigned key = KEY_DEFAULT;
    for (unsigned i = 1; i < KEY_COUNT; ++i) {
        if (buttons & buttons_for_key[i]) {
            key = i;
            break;
        }
    }
    void *dol = buttons & PAD_BUTTON_START ? load_swiss() : NULL;
    if (!dol)
        dol = load_usb(EXI_CHANNEL_1);
    if (!dol)
        dol = load_boot(&__io_gcsdb, key);
    if (!dol)
        dol = load_boot(&mmce_b, key);
    if (!dol)
        dol = load_usb(EXI_CHANNEL_0);
    if (!dol)
        dol = load_boot(&__io_gcsda, key);
    if (!dol)
        dol = load_boot(&mmce_a, key);
    if (!dol)
        dol = load_boot(&__io_gcsd2, key);
    return dol;
}

#pragma GCC diagnostic pop

int main(void)
{
    VIDEO_Init();
    PAD_Init();
    GXRModeObj *rmode = VIDEO_GetPreferredMode(NULL);
    // A previous loader may have left VI in a 240/288-line double-strike mode.
    if (rmode->xfbHeight < 480) {
        switch (rmode->viTVMode >> 2) {
        case VI_PAL:
        case VI_DEBUG_PAL:
            rmode = &TVPal576IntDfScale;
            break;
        case VI_EURGB60:
            rmode = &TVEurgb60Hz480IntDf;
            break;
        case VI_MPAL:
            rmode = &TVMpal480IntDf;
            break;
        default:
            rmode = &TVNtsc480IntDf;
            break;
        }
    }
    VIDEO_Configure(rmode);
    VIDEO_ClearFrameBuffer(rmode, __xfb, COLOR_BLACK);
    VIDEO_SetNextFramebuffer(__xfb);
    VIDEO_SetBlack(false);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    if (rmode->viTVMode & VI_NON_INTERLACE)
        VIDEO_WaitVSync();

    ui_init(rmode);
    kunai_disable();
    // Controller initialization is asynchronous. Give held shortcuts a
    // short detection window without waiting forever on an empty port.
    u16 buttons = 0;
    for (int frame = 0; frame < 5 && !buttons; ++frame) {
        VIDEO_WaitVSync();
        buttons = ui_held();
    }
    void *dol = NULL;
    for (;;) {
        if (buttons & PAD_TRIGGER_Z) {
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
        ui_message("No bootable DOL found",
                   "Check your card or boot assignment.\nDefault path  /KUNAIGC/ipl.dol");
        ui_controls("Retry", "", "Z   Menu");
        u16 keys;
        do {
            keys = ui_wait();
        } while (!(keys & (PAD_BUTTON_A | PAD_TRIGGER_Z)));
        buttons = keys & PAD_TRIGGER_Z ? PAD_TRIGGER_Z : buttons;
    }
    while (ui_held() & PAD_BUTTON_DOWN)
        VIDEO_WaitVSync();

    memcpy((void *)STUB_ADDR, stub, stub_size);
    DCFlushRange((void *)STUB_ADDR, stub_size);
    ICInvalidateRange((void *)STUB_ADDR, stub_size);
    SYS_ResetSystem(SYS_SHUTDOWN, 0, false);
    SYS_SwitchFiberEx((uintptr_t)dol, 0, 0, 0, STUB_ADDR, STUB_STACK);
    return 0;
}
