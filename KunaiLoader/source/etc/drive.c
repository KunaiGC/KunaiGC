#include "drive.h"
#include <gccore.h>
#include <ogc/lwp_watchdog.h>
#include <unistd.h>

static volatile u32 *const di = (u32 *)0xCC006000;
static volatile u32 *const pi_reset = (u32 *)0xCC003024;

#define PI_RESET_KEEP 1 // libogc2 always sets this bit when it writes here
#define PI_DRIVE_RUN 4
#define DI_STATUS_CLEAR 0x54 // Acknowledge all interrupts and mask them
#define DI_BREAK 1
#define DI_START 1
#define DI_COVER_CLEAR 4 // Acknowledge a cover change and mask its interrupt
// A drive answers about 21 ms after a reset. Do not hold up the boot for long
// on a console without one.
#define TIMEOUT_MS 200

void drive_reset(void)
{
    u32 value = *pi_reset | PI_RESET_KEEP;
    *pi_reset = value & ~PI_DRIVE_RUN;
    usleep(12);
    *pi_reset = value | PI_DRIVE_RUN;
}

static bool command(const u32 words[3])
{
    di[0] = DI_STATUS_CLEAR;
    di[1] = 0;
    for (int i = 0; i < 3; ++i)
        di[2 + i] = words[i];
    di[7] = DI_START;
    u64 start = gettime();
    while (di[7] & DI_START)
        if (diff_msec(start, gettime()) > TIMEOUT_MS)
            return false;
    di[0] = DI_STATUS_CLEAR;
    return true;
}

void drive_debug(void)
{
    static const u32 unlock[2][3] = {
        {0xFF014D41, 0x54534849, 0x54410200}, // "MATSHITA"
        {0xFF004456, 0x442D4741, 0x4D450300}, // "DVD-GAME"
    };
    // The drive reports an error for the first command even when the pair
    // unlocks it, so only a missing answer counts as a failure.
    if (!command(unlock[0]) || !command(unlock[1])) {
        // Leave the drive and its interface as the boot ROM did. The reset
        // completes the break. Without it the command would stay pending.
        di[0] = DI_BREAK;
        *pi_reset = (*pi_reset | PI_RESET_KEEP) & ~PI_DRIVE_RUN;
        usleep(12);
        di[0] = DI_STATUS_CLEAR;
    }
    // The cover reads open in reset, so starting the drive counts as a change.
    di[1] = DI_COVER_CLEAR;
}
