#include "detect.h"
#include "netmon.h"
#include <gccore.h>
#include <ogc/exi.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/mmce.h>
#include <ogc/usbgecko.h>
#include <sdcard/card_cmn.h> // card_io.h needs it
#include <sdcard/card_io.h>
#include <string.h>

enum {
    NOTHING = -1,
    UNKNOWN = -2,     // The bus is in use or the slot is still settling
    CHANNELS = 3,     // Slot A, slot B and serial port 2
    CHECK_MS = 200,   // Every slot is checked about twice a second
    SETTLE_MS = 400,  // libogc2 debounces an insertion for 300 ms
};

static unsigned present;

// An SD card in SPI mode answers its reset command. An empty adapter or port
// reads all ones. The full libogc2 startup would wait seconds for that.
static int sd_card(int chan, int port)
{
    // Mounted right now: leave the card alone.
    if (sdgecko_isInitialized(chan))
        return port;
    if (!EXI_Lock(chan, EXI_DEVICE_0, NULL))
        return UNKNOWN;
    u8 clocks[16];
    memset(clocks, 0xff, sizeof(clocks));
    if (EXI_SelectSD(chan, EXI_DEVICE_0, EXI_SPEED16MHZ)) {
        EXI_ImmEx(chan, clocks, sizeof(clocks), EXI_READ);
        EXI_Deselect(chan);
    }
    u8 reply = 0xff;
    if (EXI_Select(chan, EXI_DEVICE_0, EXI_SPEED16MHZ)) {
        u8 reset[] = {0x40, 0, 0, 0, 0, 0x95};
        if (EXI_ImmEx(chan, reset, sizeof(reset), EXI_WRITE))
            for (int i = 0; i < 16 && reply & 0x80; ++i)
                if (!EXI_ImmEx(chan, &reply, 1, EXI_READ))
                    break;
        EXI_Deselect(chan);
    }
    EXI_Unlock(chan);
    return reply == 0x01 ? port : NOTHING; // Idle state
}

// The port of the storage on a channel, NOTHING or UNKNOWN.
static int probe(int chan)
{
    if (chan == EXI_CHANNEL_2)
        return sd_card(chan, PORT_SP2);
    // Starting a network adapter holds channel 0 for seconds.
    if (chan == EXI_CHANNEL_0 && netmon_busy())
        return UNKNOWN;
    s32 state = EXI_ProbeEx(chan);
    if (state < 0)
        return NOTHING;
    u32 id;
    if (!state || !EXI_GetID(chan, EXI_DEVICE_0, &id))
        return UNKNOWN;
    if (!id && usb_isgeckoalive(chan))
        return NOTHING;
    if (!id || id == 0xffffffff)
        return sd_card(chan, PORT_SD_A + chan);
    // MMCE devices pose as memory cards. Leave network adapters and other
    // hardware alone. Real memory cards ignore the identification.
    if (id & 0xffff0000)
        return NOTHING;
    u32 mmce;
    switch (MMCE_GetDeviceID(chan, &mmce)) {
    case MMCE_RESULT_READY:
        return (u16)mmce >= 0x0101 ? PORT_MMCE_A + chan : NOTHING;
    case MMCE_RESULT_BUSY:
        return UNKNOWN;
    default:
        return NOTHING;
    }
}

static bool check(int chan)
{
    int port = probe(chan);
    if (port == UNKNOWN)
        return false;
    unsigned bits = chan == EXI_CHANNEL_2 ? 1u << PORT_SP2
                                          : (1u << PORT_MMCE_A | 1u << PORT_SD_A) << chan;
    present &= ~bits;
    if (port != NOTHING)
        present |= 1u << port;
    return true;
}

unsigned detect_all(void)
{
    u64 start = gettime();
    unsigned pending = (1u << CHANNELS) - 1;
    for (;;) {
        for (int chan = 0; chan < CHANNELS; ++chan)
            if (pending & 1u << chan && check(chan))
                pending &= ~(1u << chan);
        // A busy adapter takes too long. The list updates once it is done.
        if (netmon_busy())
            pending &= ~(1u << EXI_CHANNEL_0);
        if (!pending || diff_msec(start, gettime()) >= SETTLE_MS)
            return present;
        VIDEO_WaitVSync();
    }
}

unsigned detect_poll(void)
{
    static u64 last;
    static int chan;
    if (diff_msec(last, gettime()) >= CHECK_MS) {
        check(chan);
        chan = (chan + 1) % CHANNELS;
        last = gettime();
    }
    return present;
}
