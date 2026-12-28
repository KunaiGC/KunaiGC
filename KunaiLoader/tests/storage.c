// Host test using the real FatFs, libogc2 declarations and a simulated EXI card.
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static volatile unsigned regs[2];
static unsigned long long ticks, image_ready, debounce_until, ready_at;
static unsigned id_failures, mode_queries, slow_ms;
static bool initial_drop, reconnect_mount, require_alignment, fail_dma;
static int simulated_sleep(unsigned us)
{
    ticks += us / 1000;
    return 0;
}
#include <unistd.h>
#define usleep simulated_sleep
// EXI status bits are write-one-to-clear, not ordinary RAM.
#define MMCE_ACK(csr) (*(csr) &= ~EXI_INT)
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
    assert(++ticks < 100000);
    if (ready_at && ticks >= ready_at) {
        regs[slot] |= EXI_INT;
        ready_at = 0;
    }
    return ticks;
}

u32 diff_msec(u64 start, u64 end) { return end - start; }
s32 MMCE_ProbeEx(s32 ch)
{
    assert(ch == slot && !locked);
    if (initial_drop && ticks >= image_ready) {
        initial_drop = false;
        debounce_until = ticks + 310;
        return MMCE_RESULT_NOCARD;
    }
    if (ticks < debounce_until)
        return MMCE_RESULT_BUSY;
    regs[ch] = EXI_EXT;
    return MMCE_RESULT_READY;
}
s32 MMCE_GetDeviceID(s32 ch, u32 *id)
{
    assert(ch == slot);
    if (id_failures) {
        --id_failures;
        // A pending sector on older firmware can replace the ID after reset.
        *id = 0x7d7d7d7d;
        return MMCE_RESULT_WRONGDEVICE;
    }
    *id = 0x38420000 | version;
    return MMCE_RESULT_READY;
}
s32 EXI_Probe(s32 ch) { return ch == slot; }
void netmon_settle(void) { assert(!locked); }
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
        regs[ch] = EXI_EXT | (silent || ticks < image_ready ? 0 : EXI_INT);
        if (reconnect_mount) {
            assert(lba == 0);
            reconnect_mount = false;
            regs[ch] = EXI_EXT | EXI_EXTINT | EXI_INT;
            debounce_until = ticks + 310;
        } else if (slow_ms) {
            regs[ch] = EXI_EXT;
            ready_at = ticks + slow_ms;
        }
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
    if (fail_dma) {
        fail_dma = false;
        return 0;
    }
    if (require_alignment)
        assert(!((uintptr_t)data & 31));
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
    assert(chan == slot && !locked);
    ++mode_queries;
    // During image loading the firmware answers ID but ignores Get Access Mode.
    if (ticks < image_ready) {
        *mode = 0xff;
        return MMCE_RESULT_READY;
    }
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
    DolList page;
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
    image_ready = ticks + 1200;
    initial_drop = true;
    int before = requests;
    void *cold = load_boot(&mmce_a, KEY_DEFAULT);
    assert(cold && !memcmp(cold, disk[4], 1024) && mode_queries && requests > before);
    free(cold);
    assert(!initial_drop && ticks >= debounce_until);
    image_ready = ticks + 6000;
    before = requests;
    assert(!mmce_a.startup(&mmce_a) && ticks < image_ready && requests == before && !locked);
    image_ready = 0;
    id_failures = 1;
    cold = load_boot(&mmce_a, KEY_DEFAULT);
    assert(cold && !id_failures && !memcmp(cold, disk[4], 1024));
    free(cold);
    reconnect_mount = true;
    cold = load_boot(&mmce_a, KEY_DEFAULT);
    assert(cold && !memcmp(cold, disk[4], 1024) && !locked && !reconnect_mount);
    free(cold);
    slow_ms = 725;
    require_alignment = true;
    _Alignas(32) u8 unaligned[514] = {0};
    before = requests;
    assert(mmce_a.readSectors(&mmce_a, 4, 1, unaligned + 1));
    assert(requests == before + 1 && !memcmp(unaligned + 1, disk[4], 512));
    assert(!unaligned[0] && !unaligned[513]);
    slow_ms = 0;
    fail_dma = true;
    before = requests;
    assert(mmce_a.readSectors(&mmce_a, 5, 1, unaligned + 1));
    assert(requests == before + 2 && !memcmp(unaligned + 1, disk[5], 512) && !locked);
    puts("MMCE image loading, replug, slow SD and unaligned read tests passed");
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
    const char *backup = "/KUNAIGC/Backups/sram-DEADBEEF.bin";
    u8 saved[64];
    DolList backups;
    assert(!save_verified(&sd, &sd, backup, buf, sizeof(saved)));
    assert(!save_verified(&sd, &sd, backup, buf, sizeof(saved)));
    assert(save_verified(&sd, &sd, backup, buf + 512, sizeof(saved)));
    assert(read_exact(&sd, backup, saved, sizeof(saved)) && !memcmp(saved, buf, sizeof(saved)));
    assert(!read_exact(&sd, backup, saved, sizeof(saved)-1));
    assert(list_files(&sd, "/KUNAIGC/Backups", 0, &backups, 64) && backups.count == 1);
    assert(list_files(&sd, "/KUNAIGC/Backups", 0, &backups, 2097152) && !backups.count);
    // A later section still reports the whole number, and hidden files are left out.
    assert(!save_verified(&sd, &sd, "/KUNAIGC/Backups/._a.bin", buf, sizeof(saved)));
    assert(list_files(&sd, "/KUNAIGC/Backups", 0, &backups, 64) && backups.total == 1);
    assert(list_files(&sd, "/KUNAIGC/Backups", 1, &backups, 64) && !backups.count &&
           backups.total == 1);
    assert(!save_fat(&sd, "/a.dol", buf, sizeof(buf)));
    assert(save_fat(&sd, "/a.dol", disk[0], 512));
    payload = load_fat(&sd, "/a.dol");
    assert(payload && !memcmp(payload, buf, sizeof(buf)));
    free(payload);
    memset(buf, 0x7d, sizeof(buf));
    assert(!save_fat(&sd, "/bad.dol", buf, sizeof(buf)));
    BootPath preview;
    assert(default_path(&sd, preview) && !strcmp(preview, "/KUNAIGC/ipl.dol"));
    assert(!load_selected(&sd, "/bad.dol", NULL));
    size_t length = 0;
    payload = load_selected(&sd, "/a.dol", &length);
    assert(payload && length == 1024 && !memcmp(payload, disk[4], 1024));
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
    // START boots /swiss.dol on a card unless another DOL is assigned.
    assert(!load_boot(&sd, KEY_START));
    unsigned char swiss[512] = {0};
    make_dol(swiss);
    swiss[300] = 7;
    assert(!save_fat(&sd, "/swiss.dol", swiss, sizeof(swiss)));
    payload = load_boot(&sd, KEY_START);
    assert(payload && !memcmp(payload, swiss, sizeof(swiss)));
    free(payload);
    assert(!set_key(&sd, KEY_START, "/a.dol"));
    payload = load_boot(&sd, KEY_START);
    assert(payload && !memcmp(payload, disk[4], 1024));
    free(payload);
    test_hotkeys();
    puts("MMCE and FatFs storage tests passed");
}
