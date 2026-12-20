// Shared-mode FlipperMCE transport adapted from cubiboot's emu/mmce.c (GPLv2).
// libogc2's stock DISC_INTERFACE switches the card into exclusive SD mode.
#include "ffshim.h"
#include <ogc/exi.h>
#include <ogc/mmce.h>
#include <ogc/timesupp.h>
#include <unistd.h>
#include <string.h>

#ifndef MMCE_CSR
#define MMCE_CSR(chan) ((volatile u32 *)(0xCC006800u + 20u * (chan)))
#endif

#define EXI_INT 0x002
#define EXI_EXTINT 0x800
#define EXI_EXT 0x1000
#define EXI_STATUS 0x80A

static int channel(DISC_INTERFACE *disc)
{
    return (disc == &mmce_a || disc == &mmce_write_a) ? EXI_CHANNEL_0 : EXI_CHANNEL_1;
}

static bool startup(DISC_INTERFACE *disc)
{
    int chan = channel(disc);
    u64 start = gettime();
    s32 result;
    // Allow for EXI's 300 ms insertion debounce.
    while ((result = MMCE_ProbeEx(chan)) == MMCE_RESULT_BUSY) {
        if (diff_msec(start, gettime()) >= 500)
            return false;
        usleep(1000);
    }
    u32 id;
    return result == MMCE_RESULT_READY && MMCE_GetDeviceID(chan, &id) == MMCE_RESULT_READY &&
           (u16)id >= 0x0101 && (u16)id != 0xffff;
}

static bool inserted(DISC_INTERFACE *disc) { return EXI_Probe(channel(disc)); }

static bool shutdown(DISC_INTERFACE *disc)
{
    // Each read releases EXI and leaves the card in its original mode.
    (void)disc;
    return true;
}

static void settle(void)
{
    for (int i = 0; i < 10000; ++i)
        __asm__ volatile("nop");
}

static bool transfer(int chan, u8 *cmd, u32 length, void *data, u32 direction)
{
    settle();
    if (!EXI_Select(chan, EXI_DEVICE_0, EXI_SPEED16MHZ))
        return false;
    bool ok = EXI_ImmEx(chan, cmd, length, EXI_WRITE);
    if (ok && data) {
        settle();
        ok = EXI_DmaEx(chan, data, 512, direction);
    }
    // A shared-mode request can start the card's disconnect/reload while
    // EXI_Deselect probes it. Require the subsequent INT and mode check.
    bool present = EXI_Deselect(chan);
    return ok && (present || (cmd[1] == 0x02 && cmd[2] == MMCE_MODE_READONLY));
}

static bool lock_slot(int chan)
{
    u64 start = gettime();
    while (!EXI_Lock(chan, EXI_DEVICE_0, NULL)) {
        if (diff_msec(start, gettime()) >= 500)
            return false;
        usleep(1000);
    }

    return true;
}

static bool read_sectors(DISC_INTERFACE *disc, sec_t sector, sec_t count, void *buffer)
{
    if (!count || count > UINT16_MAX || sector > UINT32_MAX - (count - 1))
        return false;
    int chan = channel(disc);
    volatile u32 *csr = MMCE_CSR(chan);
    u64 start;
    if (!lock_slot(chan))
        return false;
    u8 *out = buffer;
    int retries = 3;
    bool request = true;
    while (count) {
        if (request) {
            u8 cmd[] = {0x8B,        0x20,   sector >> 24, sector >> 16,
                        sector >> 8, sector, count >> 8,   count};
            // INT and EXTINT are write-one-to-clear. Preserve the other controls.
            *csr = (*csr & (0x3FFF & ~EXI_STATUS)) | EXI_INT | EXI_EXTINT;
            if (!transfer(chan, cmd, sizeof(cmd), NULL, EXI_READ))
                break;
            request = false;
        }
        start = gettime();
        while (!(*csr & EXI_INT) && diff_msec(start, gettime()) < 100) {
        }
        if ((*csr & (EXI_EXTINT | EXI_EXT)) != EXI_EXT)
            break;
        if (!(*csr & EXI_INT)) {
            if (!retries--)
                break;
            request = true; // Reissue only the unread suffix after a lost command.
            continue;
        }
        *csr = (*csr & (0x3FFF & ~EXI_STATUS)) | EXI_INT;
        u8 cmd[] = {0x8B, 0x21, 0x00};
        if (!transfer(chan, cmd, sizeof(cmd), out, EXI_READ) ||
            (*csr & (EXI_EXTINT | EXI_EXT)) != EXI_EXT)
            break;
        out += 512;
        ++sector;
        --count;
    }
    EXI_Unlock(chan);
    return count == 0;
}

#define MMCE_SLOT(chan, slot)                                                                      \
    {.ioType = DEVICE_TYPE_GAMECUBE_MMCE(chan),                                                    \
     .features = FEATURE_MEDIUM_CANREAD | slot,                                                    \
     .startup = startup,                                                                           \
     .isInserted = inserted,                                                                       \
     .readSectors = read_sectors,                                                                  \
     .shutdown = shutdown,                                                                         \
     .bytesPerSector = 512}

DISC_INTERFACE mmce_a = MMCE_SLOT(0, FEATURE_GAMECUBE_SLOTA);
DISC_INTERFACE mmce_b = MMCE_SLOT(1, FEATURE_GAMECUBE_SLOTB);

// Separate install interfaces keep all boot probes and menu previews shared.
// Poll the same device interrupts as shared reads. A refused operation may
// never assert INT, so do not enter the stock driver's unbounded MMCE_Sync.
static bool wait_ready(int chan, unsigned timeout, bool reattach)
{
    volatile u32 *csr = MMCE_CSR(chan);
    u64 start = gettime();
    do {
        u32 status = *csr;
        if (!reattach && (status & (EXI_EXTINT | EXI_EXT)) != EXI_EXT)
            return false;
        if ((status & (EXI_INT | EXI_EXT)) == (EXI_INT | EXI_EXT)) {
            *csr = (status & (0x3FFF & ~EXI_STATUS)) | EXI_INT | EXI_EXTINT;
            return true;
        }
        if (reattach)
            usleep(1000);
    } while (diff_msec(start, gettime()) < timeout);
    return false;
}

static bool change_mode(DISC_INTERFACE *disc, u8 mode)
{
    int chan = channel(disc);
    volatile u32 *csr = MMCE_CSR(chan);
    if (!lock_slot(chan))
        return false;
    u8 cmd[] = {0x8B, 0x02, mode};
    *csr = (*csr & (0x3FFF & ~EXI_STATUS)) | EXI_INT | EXI_EXTINT;
    bool ok = transfer(chan, cmd, sizeof(cmd), NULL, EXI_WRITE) &&
              wait_ready(chan, 5000, mode == MMCE_MODE_READONLY);
    EXI_Unlock(chan);
    // Returning to shared mode can briefly disconnect and reload the card.
    if (!ok || (mode == MMCE_MODE_READONLY && !startup(disc)))
        return false;
    u8 actual;
    return MMCE_GetAccessMode(chan, &actual) == MMCE_RESULT_READY && actual == mode;
}

static bool release_writer(DISC_INTERFACE *disc) { return change_mode(disc, MMCE_MODE_READONLY); }

static bool start_writer(DISC_INTERFACE *disc)
{
    if (!startup(disc))
        return false;
    if (change_mode(disc, MMCE_MODE_READWRITE))
        return true;
    // The device may have switched even if the acknowledgement was lost.
    if (inserted(disc))
        release_writer(disc);
    return false;
}

static bool writer_write(DISC_INTERFACE *disc, sec_t sector, sec_t count, const void *data)
{
    int chan = channel(disc);
    volatile u32 *csr = MMCE_CSR(chan);
    if (!count || count > UINT16_MAX || sector > UINT32_MAX - (count - 1) || !lock_slot(chan))
        return false;
    u8 request[] = {0x8B, 0x22, sector >> 24, sector >> 16, sector >> 8, sector, count >> 8, count};
    u8 send[] = {0x8B, 0x23};
    *csr = (*csr & (0x3FFF & ~EXI_STATUS)) | EXI_INT | EXI_EXTINT;
    bool ok =
        transfer(chan, request, sizeof(request), NULL, EXI_WRITE) && wait_ready(chan, 1000, false);
    const u8 *ptr = data;
    // Never replay an ambiguous write. Each acknowledgement, including the
    // last one, means the device has finished writing the sector to microSD.
    while (ok && count--) {
        static u8 bounce[512] __attribute__((aligned(32)));
        void *buf = (void *)ptr;
        if ((uintptr_t)ptr & 31)
            buf = memcpy(bounce, ptr, 512);
        ok = transfer(chan, send, sizeof(send), buf, EXI_WRITE) && wait_ready(chan, 2000, false);
        ptr += 512;
    }
    EXI_Unlock(chan);
    return ok;
}

#define MMCE_WRITER(chan, slot)                                                                    \
    {.ioType = DEVICE_TYPE_GAMECUBE_MMCE(chan),                                                    \
     .features = FEATURE_MEDIUM_CANREAD | FEATURE_MEDIUM_CANWRITE | slot,                          \
     .startup = start_writer,                                                                      \
     .isInserted = inserted,                                                                       \
     .readSectors = read_sectors,                                                                  \
     .writeSectors = writer_write,                                                                 \
     .shutdown = release_writer,                                                                   \
     .bytesPerSector = 512}

DISC_INTERFACE mmce_write_a = MMCE_WRITER(0, FEATURE_GAMECUBE_SLOTA);
DISC_INTERFACE mmce_write_b = MMCE_WRITER(1, FEATURE_GAMECUBE_SLOTB);
