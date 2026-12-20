// Host test using the real FatFs, libogc2 declarations and a simulated EXI card.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static volatile unsigned regs[2];
#define MMCE_CSR(chan) (&regs[chan])
#include "../source/etc/mmce.c"

static bool exclusive, refuse_mode, fail_io, fail_shutdown, lost_mode, lost_write;
static int starts, stops;
static bool reloading;
static u8 disk[128][512];
static int slot, requests, sectors, version = 0x101;
static u32 lba, remaining;
static bool locked, selected, silent, removed, lose_second;

u64 gettime(void)
{
    static u64 ticks;
    assert(++ticks < 100000);
    return ticks;
}

u32 diff_msec(u64 start, u64 end) { return end - start; }
s32 MMCE_ProbeEx(s32 ch)
{
    assert(ch == slot);
    return MMCE_RESULT_READY;
}
s32 MMCE_GetDeviceID(s32 ch, u32 *id)
{
    assert(ch == slot);
    *id = 0x38420000 | version;
    return MMCE_RESULT_READY;
}
s32 EXI_Probe(s32 ch) { return ch == slot; }
s32 EXI_Lock(s32 ch, s32 dev, EXICallback cb)
{
    assert(ch == slot && !dev && !cb && !locked);
    locked = true;
    return 1;
}
s32 EXI_Unlock(s32 ch)
{
    assert(ch == slot && locked && !selected);
    locked = false;
    return 1;
}
s32 EXI_Select(s32 ch, s32 dev, s32 speed)
{
    assert(ch == slot && !dev && speed == EXI_SPEED16MHZ && locked && !selected);
    selected = true;
    return 1;
}
s32 EXI_Deselect(s32 ch)
{
    assert(ch == slot && selected);
    selected = false;
    if (reloading) {
        reloading = false;
        return 0;
    }
    return 1;
}
s32 EXI_ImmEx(s32 ch, void *data, u32 len, u32 mode)
{
    u8 *cmd = data;
    assert(ch == slot && selected && mode == EXI_WRITE && cmd[0] == 0x8B);
    if (cmd[1] == 0x02) {
        assert(len == 3);
        exclusive = cmd[2] == MMCE_MODE_READWRITE;
        reloading = !exclusive;
        if (exclusive)
            ++starts;
        else
            ++stops;
        regs[ch] = EXI_EXT | ((exclusive ? lost_mode : fail_shutdown) ? 0 : EXI_INT);
    } else if (cmd[1] == 0x23) {
        assert(exclusive && len == 2 && remaining);
        regs[ch] = EXI_EXT;
        if (fail_io)
            return 0;
    } else if (cmd[1] == 0x20 || cmd[1] == 0x22) {
        assert(cmd[1] == 0x20 || exclusive);
        assert(len == 8);
        ++requests;
        lba = ((u32)cmd[2] << 24) | (cmd[3] << 16) | (cmd[4] << 8) | cmd[5];
        remaining = (cmd[6] << 8) | cmd[7];
        assert(remaining && lba + remaining <= 128);
        regs[ch] = EXI_EXT | (silent ? 0 : EXI_INT);
    } else {
        assert(len == 3 && cmd[1] == 0x21 && cmd[2] == 0 && remaining);
        regs[ch] = EXI_EXT;
    }
    return 1;
}
s32 EXI_DmaEx(s32 ch, void *data, u32 len, u32 mode)
{
    assert(ch == slot && selected && len == 512);
    if (mode == EXI_WRITE) {
        assert(exclusive && remaining && !((uintptr_t)data & 31));
        memcpy(disk[lba++], data, 512);
        --remaining;
        regs[ch] = EXI_EXT | (lost_write ? 0 : EXI_INT);
        return 1;
    }
    assert(mode == EXI_READ);
    memcpy(data, disk[lba++], 512);
    ++sectors;
    if (--remaining && !lose_second)
        regs[ch] |= EXI_INT;
    if (removed && lba == 6)
        regs[ch] = 0;
    return 1;
}

static bool write_sd(DISC_INTERFACE *dev, sec_t sector, sec_t count, const void *data)
{
    (void)dev;
    assert(sector + count <= 128);
    memcpy(disk[sector], data, count * 512);
    return true;
}

s32 MMCE_GetAccessMode(s32 chan, u8 *mode)
{
    assert(chan == slot);
    *mode = exclusive && !refuse_mode ? MMCE_MODE_READWRITE : MMCE_MODE_READONLY;
    return MMCE_RESULT_READY;
}

static void make_dol(u8 *data)
{
    memset(data, 0, 256);
    data[2] = 1; // text starts at file offset 256
    data[0x48] = data[0xe0] = 0x80;
    data[0x4a] = data[0xe2] = 0x31;
    data[0x93] = 4;
}

static void test_hotkeys(void)
{
    KeyMap map;
    DolPage page;
    Bundle package = {.count = 1};
    unsigned char bytes[1030];
    memset(bytes, 0x7d, sizeof(bytes));
    make_dol(bytes + 1);
    package.files[0].data = bytes + 1;
    package.files[0].size = sizeof(bytes) - 1;
    const char *path = "/KUNAIGC/apps/launcher.dol";
    slot = 0;
    assert(!install_key(&mmce_write_a, path, &package, KEY_X, false));
    assert(!exclusive && starts == 1 && stops == 1);
    assert(read_keys(&mmce_a, &map) && !strcmp(map.bindings[KEY_X], path));
    assert(map.legacy[KEY_A] && map.legacy[KEY_DEFAULT]);
    assert(list_dols(&mmce_a, "/KUNAIGC/apps", 0, &page) && page.count == 1);
    assert(!strcasecmp(page.names[0], "launcher.dol"));
    void *data = load_boot(&mmce_a, KEY_X);
    assert(data && !memcmp(data, bytes + 1, sizeof(bytes) - 1));
    free(data);
    assert(starts == 1 && stops == 1);
    assert(install_key(&mmce_write_a, path, &package, KEY_B, false));
    assert(!exclusive && starts == 2 && stops == 2);
    slot = 1;
    assert(!set_key(&mmce_write_b, KEY_A, path));
    assert(!set_key(&mmce_write_b, KEY_X, "/a.dol"));
    assert(set_key(&mmce_write_b, KEY_X, "/missing.dol"));
    assert(set_key(&mmce_write_b, KEY_X, "/../a.dol"));
    assert(read_keys(&mmce_b, &map) && !strcmp(map.bindings[KEY_X], "/a.dol"));
    data = load_boot(&mmce_b, KEY_A);
    assert(data && !memcmp(data, bytes + 1, sizeof(bytes) - 1));
    free(data);
    assert(!set_key(&mmce_write_b, KEY_A, NULL));
    data = load_boot(&mmce_b, KEY_A);
    assert(data && !memcmp(data, disk[4], 1024));
    free(data);
    lost_mode = true;
    assert(!mmce_write_b.startup(&mmce_write_b) && !locked && !exclusive);
    lost_mode = false;
    assert(mmce_write_b.startup(&mmce_write_b));
    lost_write = true;
    assert(!mmce_write_b.writeSectors(&mmce_write_b, 126, 1, bytes + 1) && !locked);
    lost_write = false;
    assert(mmce_write_b.shutdown(&mmce_write_b));
    refuse_mode = true;
    assert(set_key(&mmce_write_b, KEY_Y, path));
    refuse_mode = false;
    fail_io = true;
    assert(set_key(&mmce_write_b, KEY_Y, path));
    fail_io = false;
    fail_shutdown = true;
    assert(set_key(&mmce_write_b, KEY_B, NULL));
    fail_shutdown = false;
    assert(!exclusive && starts == stops);
    puts("Exclusive MMCE lifecycle and hotkey tests passed");
}

int main(void)
{
    // FAT12 volume with /KUNAIGC/IPL.DOL spanning clusters 3 and 4.
    u8 boot[] = {0xeb, 0x3c, 0x90, 'M', 'S', 'D', 'O', 'S', '5', '.',  '0', 0,
                 2,    1,    1,    0,   1,   16,  0,   128, 0,   0xf8, 1,   0};
    memcpy(disk[0], boot, sizeof(boot));
    memcpy(disk[0] + 54, "FAT12   ", 8);
    disk[0][510] = 0x55;
    disk[0][511] = 0xaa;
    memcpy(disk[1], (u8[]){0xf8, 0xff, 0xff, 0xff, 0x4f, 0, 0xff, 0x0f}, 8);
    memcpy(disk[2], "KUNAIGC    ", 11);
    disk[2][11] = 0x10;
    disk[2][26] = 2;
    memcpy(disk[3], "IPL     DOL", 11);
    disk[3][26] = 3;
    disk[3][29] = 4;
    memset(disk[4], 0x12, 512);
    make_dol(disk[4]);
    memset(disk[5], 0x34, 512);

    const char *path = "/KUNAIGC/ipl.dol";
    assert(!allocate_dol(255) && !allocate_dol(0x100000100ULL));
    version = 0x100;
    assert(!load_fat(&mmce_a, path) && !requests);
    version = 0x101;
    silent = true;
    assert(!load_fat(&mmce_a, path) && requests == 4 && !locked);
    silent = false;
    assert(!load_fat(&mmce_a, "/missing.dol"));
    removed = true;
    assert(!load_fat(&mmce_a, path) && !locked);
    removed = false;
    slot = 1;
    void *payload = load_fat(&mmce_b, path);
    assert(payload && !memcmp(payload, disk[4], 1024) && !locked);
    free(payload);

    u8 buf[1024];
    requests = sectors = 0;
    lose_second = true;
    assert(mmce_b.readSectors(&mmce_b, 4, 2, buf));
    assert(requests == 2 && sectors == 2 && !memcmp(buf, disk[4], 1024));
    assert(!mmce_b.readSectors(&mmce_b, UINT32_MAX, 2, buf));
    assert(!mmce_b.readSectors(&mmce_b, 0, 65536, buf));
    assert(!locked && !selected);
    lose_second = false;
    assert(save_fat(&mmce_b, "/a.dol", buf, sizeof(buf)));
    DISC_INTERFACE sd = {.startup = startup,
                         .isInserted = inserted,
                         .readSectors = read_sectors,
                         .shutdown = shutdown,
                         .writeSectors = write_sd,
                         .features = FEATURE_MEDIUM_CANWRITE | FEATURE_MEDIUM_CANREAD};
    assert(!save_fat(&sd, "/a.dol", buf, sizeof(buf)));
    assert(save_fat(&sd, "/a.dol", disk[0], 512));
    payload = load_fat(&sd, "/a.dol");
    assert(payload && !memcmp(payload, buf, sizeof(buf)));
    free(payload);
    memset(buf, 0x7d, sizeof(buf));
    assert(!save_fat(&sd, "/bad.dol", buf, sizeof(buf)));
    BootPath preview;
    assert(default_path(&sd, preview) && !strcmp(preview, "/KUNAIGC/ipl.dol"));
    assert(!load_selected(&sd, "/bad.dol"));
    payload = load_selected(&sd, "/a.dol");
    assert(payload && !memcmp(payload, disk[4], 1024));
    free(payload);
    assert(!set_key(&sd, KEY_DEFAULT, "/a.dol"));
    assert(default_path(&sd, preview) && !strcmp(preview, "/a.dol"));
    assert(!set_key(&sd, KEY_DEFAULT, NULL));
    assert(set_key(&sd, KEY_Y, "/bad.dol"));
    assert(!save_fat(&sd, "/KUNAIGC/a.key", "/bad.dol", 8));
    payload = load_boot(&sd, KEY_A);
    assert(payload && !memcmp(payload, disk[4], 1024));
    free(payload);
    assert(!save_fat(&sd, "/KUNAIGC/up.bak", "/a.dol", 6));
    payload = load_boot(&sd, KEY_UP);
    assert(payload && !memcmp(payload, disk[4], 1024));
    free(payload);
    assert(!set_key(&sd, KEY_UP, NULL) && !load_boot(&sd, KEY_UP));
    test_hotkeys();
    puts("MMCE and FatFs storage tests passed");
}
