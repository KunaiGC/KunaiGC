// Exercise the real LittleFS callbacks against failed EXI transactions.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <ogc/exi.h>
#include "../source/kunaigc/kunaigc.c"

static bool locked, selected, busy, deny_lock, deny_select;
static unsigned transactions, fail_at, polls;
static u64 ticks;
u64 gettime(void) { return ticks; }
u32 diff_msec(u64 start, u64 end) { return end - start; }
int usleep(useconds_t delay)
{
    ticks += delay / 1000;
    assert(ticks < 3000);
    return 0;
}
void netmon_settle(void) { assert(!locked); }
s32 EXI_LockEx(s32 chan, s32 dev)
{
    assert(!chan && dev == EXI_DEVICE_1 && !locked);
    locked = !deny_lock;
    return locked;
}
s32 EXI_Select(s32 chan, s32 dev, s32 speed)
{
    assert(!chan && dev == EXI_DEVICE_1 && !selected && locked);
    assert(speed == EXI_SPEED8MHZ || speed == EXI_SPEED32MHZ);
    selected = !deny_select;
    return selected;
}
s32 EXI_Deselect(s32 chan)
{
    assert(!chan && selected && locked);
    selected = false;
    return 1;
}
s32 EXI_Unlock(s32 chan)
{
    assert(!chan && locked && !selected);
    locked = false;
    return 1;
}
s32 EXI_ImmEx(s32 chan, void *data, u32 size, u32 mode)
{
    assert(!chan && locked && selected && size);
    if (++transactions == fail_at)
        return 0;
    if (mode == EXI_READ) {
        memset(data, busy ? 1 : 0, size);
        ++polls;
    }
    return 1;
}
int main(void)
{
    u8 page[256] = {0};
    deny_lock = true;
    assert(kunai_read(&cfg, 0, 0, page, sizeof(page)) == LFS_ERR_IO && !locked);
    deny_lock = false;
    deny_select = true;
    assert(kunai_erase(&cfg, 0) == LFS_ERR_IO && !locked);
    deny_select = false;
    fail_at = 3;
    assert(kunai_read(&cfg, 0, 0, page, sizeof(page)) == LFS_ERR_IO && !locked);
    fail_at = transactions + 7;
    assert(kunai_write(&cfg, 0, 0, page, sizeof(page)) == LFS_ERR_IO && !locked);
    busy = true;
    assert(kunai_erase(&cfg, 0) == LFS_ERR_IO && !locked && polls == 2000);
    busy = false;
    assert(kunai_write(&cfg, 0, 0, page, sizeof(page)) == 0 && !locked && polls == 2001);
    puts("Flash lock, transfer failure and busy timeout tests passed");
}
