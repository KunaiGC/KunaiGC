#include "console_io.h"
#include "netmon.h"
#include "../kunaigc/kunaigc.h"
#include "../ui.h"
#include <ogc/exi.h>
#include <string.h>

extern syssram *__SYS_LockSram(void);
extern u32 __SYS_UnlockSram(u32 write);
extern u32 __SYS_SyncSram(void);
_Static_assert(sizeof(syssram) + sizeof(syssramex) == SRAM_BYTES, "Unexpected SRAM layout");

// Use bounded attempts rather than libogc's unbounded ROM read loop.
static bool read_chip(u32 command, void *data, u32 length, bool rom)
{
    for (int attempt = 0; attempt < 3; ++attempt) {
        if (EXI_LockEx(0, EXI_DEVICE_1)) {
            bool ok = EXI_Select(0, EXI_DEVICE_1, rom ? EXI_SPEED32MHZ : EXI_SPEED8MHZ);
            if (ok) {
                ok = EXI_ImmEx(0, &command, 4, EXI_WRITE) &&
                     (rom ? EXI_DmaEx(0, data, length, EXI_READ)
                          : EXI_ImmEx(0, data, length, EXI_READ));
                ok = EXI_Deselect(0) && ok;
            }
            if (EXI_Unlock(0) && ok)
                return true;
        }
        usleep(1000);
    }
    return false;
}

bool read_sram(Sram *out)
{
    Sram check;
    netmon_settle();
    return kunai_disable() && __SYS_SyncSram() && read_chip(0x20000100, out, sizeof(*out), false) &&
           read_chip(0x20000100, &check, sizeof(check), false) &&
           !memcmp(&check, out, sizeof(check));
}

bool write_sram(const Sram *before, const Sram *after)
{
    Sram current;
    if (!sram_valid(after) || !read_sram(&current) || memcmp(before, &current, sizeof(current)))
        return false;
    // Update libogc's cache as well, so shutdown cannot undo the restore.
    syssram *cache = __SYS_LockSram();
    if (!cache)
        return false;
    memcpy((void *)cache, after->bytes, SRAM_BYTES);
    __SYS_UnlockSram(1);
    for (int i = 0; i < 500 && !__SYS_SyncSram(); ++i)
        usleep(1000);
    return read_sram(&current) && !memcmp(after, &current, sizeof(current));
}

bool read_ipl(uint8_t *image)
{
    netmon_settle();
    if (!kunai_disable())
        return false;
    _Alignas(32) uint8_t check[1024];
    for (unsigned offset = 0; offset < IPL_BYTES; offset += sizeof(check)) {
        if (!(offset % 65536)) {
            ui_progress("Reading IPL twice", 100 * offset / IPL_BYTES, NULL);
            if (ui_held() & PAD_BUTTON_B)
                return false;
        }
        if (!read_chip(offset << 6, image + offset, sizeof(check), true) ||
            !read_chip(offset << 6, check, sizeof(check), true) ||
            memcmp(image + offset, check, sizeof(check)))
            return false;
    }
    for (unsigned i = 1; i < IPL_BYTES; ++i)
        if (image[i] != image[0])
            return true;
    return false;
}
