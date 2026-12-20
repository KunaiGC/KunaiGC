#include "gecko.h"
#include "dol.h"
#include "ffshim.h"
#include "../ui.h"
#include "../packages/catalog.h"
#include <ogc/exi.h>
#include <ogc/usbgecko.h>
#include <stdlib.h>
#include <unistd.h>

#define PC_READY 0x80
#define PC_OK 0x81
#define GC_READY 0x88
#define GC_OK 0x89

static void *receive(int channel, u8 data)
{
    if (data == PC_READY) {
        usleep(100000);
        data = GC_OK;
        if (usb_sendbuffer_safe_ex(channel, &data, 1, 1000000) != 1)
            return NULL;
    }
    u32 size;
    if (usb_recvbuffer_safe_ex(channel, &size, sizeof(size), 1000000) != sizeof(size))
        return NULL;
    size = __builtin_bswap32(size);
    u8 *payload = allocate_dol(size);
    if (!payload)
        return NULL;
    for (u32 offset = 0; offset < size;) {
        int chunk = size - offset < 0xF7D8u ? size - offset : 0xF7D8u;
        if (usb_recvbuffer_safe_ex(channel, payload + offset, chunk, 1000000) != chunk) {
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

// Offer an upload to both adapters before START, hotkeys or storage. Poll
// both so an idle adapter in B cannot prevent an active host in A booting.
void *gecko_boot(u16 *buttons)
{
    bool pending[2] = {false, false};
    for (int ch = EXI_CHANNEL_1; ch >= EXI_CHANNEL_0; --ch) {
        if (!usb_isgeckoalive(ch))
            continue;
        usb_flush(ch);
        u8 ready = GC_READY;
        pending[ch] = usb_sendbuffer_safe_ex(ch, &ready, 1, 100000) == 1;
    }
    bool shown = false;
    while (pending[0] || pending[1]) {
        for (int ch = EXI_CHANNEL_1; ch >= EXI_CHANNEL_0; --ch) {
            u8 reply;
            if (!pending[ch])
                continue;
            if (!EXI_Probe(ch)) {
                pending[ch] = false;
                continue;
            }
            if (usb_recvbuffer_safe_ex(ch, &reply, 1, 1) != 1 ||
                (reply != PC_READY && reply != PC_OK))
                continue;
            void *dol = receive(ch, reply);
            if (dol)
                return dol;
            pending[ch] = false;
        }
        if ((!pending[0] && !pending[1]) || (*buttons & PAD_TRIGGER_Z))
            break;
        if (!shown) {
            refresh_flash();
            ui_message("USB Gecko", "Waiting for an upload...");
            ui_controls("", "", NAV_MENU);
            ui_present();
            shown = true;
        }
        VIDEO_WaitVSync();
        *buttons |= ui_held() & PAD_TRIGGER_Z;
    }
    return NULL;
}
