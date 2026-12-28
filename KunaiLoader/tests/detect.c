// Classify what is plugged into the storage ports, on a simulated EXI bus.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../source/etc/detect.c"

static struct {
    int probe;  // As EXI_ProbeEx: 1 ready, 0 settling, -1 empty
    u32 id;     // EXI ID
    u16 mmce;   // MMCE version, 0 if it does not answer
    bool gecko; // USB Gecko
    bool sd;    // SD card behind an adapter
    bool locked, mounted, selected, reset;
    unsigned identified, settles_at;
} bus[3];
static u64 now;
static bool starting_network;

u64 gettime(void) { return now; }
u32 diff_msec(u64 start, u64 end) { return end - start; }
void VIDEO_WaitVSync(void) { now += 16; }
bool netmon_busy(void) { return starting_network; }

s32 EXI_ProbeEx(s32 chan)
{
    if (bus[chan].settles_at && now >= bus[chan].settles_at)
        bus[chan].probe = 1;
    return bus[chan].probe;
}
s32 EXI_GetID(s32 chan, s32 dev, u32 *id)
{
    assert(chan < 2 && dev == EXI_DEVICE_0 && bus[chan].probe == 1);
    *id = bus[chan].id;
    return 1;
}
int usb_isgeckoalive(s32 chan) { return bus[chan].gecko; }
s32 MMCE_GetDeviceID(s32 chan, u32 *id)
{
    ++bus[chan].identified;
    *id = 0x3c000000 | bus[chan].mmce;
    return bus[chan].mmce ? MMCE_RESULT_READY : MMCE_RESULT_WRONGDEVICE;
}
bool sdgecko_isInitialized(s32 chan) { return bus[chan].mounted; }
s32 EXI_Lock(s32 chan, s32 dev, EXICallback cb)
{
    assert(dev == EXI_DEVICE_0 && !cb);
    if (bus[chan].locked)
        return 0;
    bus[chan].locked = true;
    return 1;
}
s32 EXI_Unlock(s32 chan)
{
    assert(bus[chan].locked && !bus[chan].selected);
    bus[chan].locked = false;
    return 1;
}
s32 EXI_Select(s32 chan, s32 dev, s32 freq)
{
    (void)freq;
    assert(dev == EXI_DEVICE_0 && bus[chan].locked && !bus[chan].selected);
    bus[chan].selected = true;
    return 1;
}
s32 EXI_SelectSD(s32 chan, s32 dev, s32 freq) { return EXI_Select(chan, dev, freq); }
s32 EXI_Deselect(s32 chan)
{
    assert(bus[chan].selected);
    bus[chan].selected = false;
    return 1;
}
s32 EXI_ImmEx(s32 chan, void *data, u32 length, u32 mode)
{
    assert(bus[chan].selected && !bus[chan].mounted);
    u8 *bytes = data;
    if (mode == EXI_WRITE) {
        assert(length == 6 && bytes[0] == 0x40 && bytes[5] == 0x95);
        bus[chan].reset = true;
    } else {
        memset(data, 0xff, length);
        if (length == 1 && bus[chan].reset && bus[chan].sd) {
            bytes[0] = 0x01;
            bus[chan].reset = false;
        }
    }
    return 1;
}

static void unplug(void)
{
    memset(bus, 0, sizeof(bus));
    bus[0].probe = bus[1].probe = -1;
    bus[2].probe = 1;
}

static void insert(int chan, u32 id)
{
    bus[chan].probe = 1;
    bus[chan].id = id;
}

#define BIT(port) (1u << (port))

int main(void)
{
    unplug();
    assert(!detect_all() && !now);

    // MMCE device in slot A, USB Gecko in slot B.
    insert(0, 0x04);
    bus[0].mmce = 0x0101;
    insert(1, 0);
    bus[1].gecko = true;
    assert(detect_all() == BIT(PORT_MMCE_A));
    assert(!bus[1].identified && !bus[1].reset);

    // SD adapter, real memory card and SD2SP2.
    unplug();
    insert(0, 0xffffffff);
    bus[0].sd = true;
    insert(1, 0x80);
    bus[2].sd = true;
    assert(detect_all() == (BIT(PORT_SD_A) | BIT(PORT_SP2)));

    // An adapter without a card. Some read as 0.
    bus[0].sd = bus[2].sd = false;
    assert(!detect_all());
    bus[0].id = 0;
    bus[0].sd = true;
    assert(detect_all() == BIT(PORT_SD_A));

    // Network adapters are not asked for an MMCE ID.
    unplug();
    insert(0, 0x04020200);
    assert(!detect_all() && !bus[0].identified);

    // A fresh insertion settles first.
    unplug();
    insert(1, 0x04);
    bus[1].mmce = 0x0101;
    bus[1].probe = 0;
    bus[1].settles_at = now + 300;
    assert(detect_all() == BIT(PORT_MMCE_B));

    // A busy bus keeps the last result, and a mounted card is left alone.
    bus[1].probe = -1;
    bus[1].settles_at = 0;
    bus[2].sd = true;
    assert(detect_all() == BIT(PORT_SP2));
    bus[2].sd = false;
    bus[2].locked = true;
    assert(detect_all() == BIT(PORT_SP2));
    bus[2].locked = false;
    bus[2].mounted = true;
    assert(detect_all() == BIT(PORT_SP2));
    bus[2].mounted = false;
    assert(!detect_all());

    // A starting network adapter owns slot A: no waiting.
    starting_network = true;
    insert(0, 0x04);
    bus[0].mmce = 0x0101;
    u64 before = now;
    assert(!detect_all() && now == before && !bus[0].identified);
    starting_network = false;

    // Polling checks one channel at a time.
    unplug();
    detect_all();
    insert(0, 0x04);
    bus[0].mmce = 0x0101;
    bus[2].sd = true;
    unsigned ports = 0, polls = 0;
    for (; ports != (BIT(PORT_MMCE_A) | BIT(PORT_SP2)); ++polls) {
        assert(polls < 100);
        now += 16;
        ports = detect_poll();
    }
    assert(bus[0].identified == 1 && polls > 13);
    bus[0].probe = -1;
    for (polls = 0; detect_poll() != BIT(PORT_SP2); ++polls) {
        assert(polls < 100);
        now += 16;
    }
    puts("Port detection passed");
}
