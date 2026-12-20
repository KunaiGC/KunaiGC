#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ogc/system.h>
#include "../source/etc/console_io.c"
#include <zlib.h>

static Sram chip, cache;
static bool locked, selected, fail_io, bad_readback, cancel;
static unsigned writes, reads;
static u32 command;

bool kunai_disable(void) { return !locked; }
u32 __SYS_SyncSram(void) { return 1; }
syssram *__SYS_LockSram(void) { return (syssram *)&cache; }
u32 __SYS_UnlockSram(u32 write)
{
    assert(write);
    ++writes;
    chip = cache;
    if (bad_readback)
        chip.bytes[42] ^= 1;
    return 1;
}
void ui_progress(const char *title, unsigned percent, const char *hint)
{
    assert(title && percent <= 100 && !hint);
}
u16 ui_held(void) { return cancel ? PAD_BUTTON_B : 0; }
s32 EXI_Lock(s32 ch, s32 dev, EXICallback cb)
{
    assert(ch == 0 && dev == EXI_DEVICE_1 && !locked && !cb);
    locked = true;
    return 1;
}
s32 EXI_Unlock(s32 ch)
{
    assert(!ch && locked && !selected);
    locked = false;
    return 1;
}
s32 EXI_Select(s32 ch, s32 dev, s32 speed)
{
    assert(!ch && dev == EXI_DEVICE_1 && locked && !selected);
    assert(speed == EXI_SPEED8MHZ || speed == EXI_SPEED32MHZ);
    selected = true;
    return 1;
}
s32 EXI_Deselect(s32 ch)
{
    assert(!ch && selected);
    selected = false;
    return 1;
}
s32 EXI_ImmEx(s32 ch, void *data, u32 len, u32 mode)
{
    assert(!ch && selected);
    if (mode == EXI_WRITE) {
        assert(len == 4);
        memcpy(&command, data, 4);
        return 1;
    }
    assert(mode == EXI_READ && len == SRAM_BYTES && command == 0x20000100);
    ++reads;
    memcpy(data, &chip, len);
    return !fail_io;
}
s32 EXI_DmaEx(s32 ch, void *data, u32 len, u32 mode)
{
    assert(!ch && selected && len == 1024 && mode == EXI_READ);
    assert(!((uintptr_t)data & 31));
    memset(data, command >> 16, len);
    if (bad_readback && (reads++ & 1))
        *(u8 *)data ^= 1;
    return !fail_io;
}

int main(void)
{
    for (unsigned i = 20; i < SRAM_BYTES; ++i)
        chip.bytes[i] = i;
    chip.bytes[18] = 2;
    chip.bytes[19] = 5;
    sram_checksum(&chip);
    assert(!memcmp(chip.bytes, (u8[]){2, 5, 0xfd, 0xf7}, 4));
    Sram original, edit;
    fail_io = true;
    assert(!read_sram(&original) && !locked && reads == 3);
    fail_io = false;
    assert(read_sram(&original) && sram_valid(&original));
    char name[64];
    snprintf(name, sizeof(name), "/KUNAIGC/Backups/sram-%08X.bin",
             (unsigned)crc32(0, original.bytes, 64));
    assert(sram_backup_valid(name, &original));
    edit = original;
    edit.bytes[47] ^= 1;
    assert(!sram_backup_valid(name, &edit));
    edit = original;
    for (unsigned i = 0; i < 5; ++i)
        assert(sram_edit(&edit, i, 1));
    assert(edit.bytes[18] == 3 && edit.bytes[19] == 0x81 && edit.bytes[16] == 1 &&
           edit.bytes[17] == 64);
    assert(!memcmp(edit.bytes + 20, original.bytes + 20, 44));
    assert(sram_valid(&edit));
    chip.bytes[60] ^= 1;
    assert(!write_sram(&original, &edit) && !writes);
    chip = original;
    edit.bytes[0] ^= 1;
    assert(!write_sram(&original, &edit) && !writes);
    edit.bytes[0] ^= 1;
    assert(write_sram(&original, &edit) && writes == 1);
    bad_readback = true;
    assert(!write_sram(&edit, &original) && writes == 2);
    u8 *image = aligned_alloc(32, IPL_BYTES);
    assert(image && !read_ipl(image) && !locked);
    bad_readback = false;
    cancel = true;
    assert(!read_ipl(image) && !locked);
    cancel = false;
    assert(read_ipl(image) && image[1024] == 1 && image[IPL_BYTES - 1] == 255);
    assert(!ipl_revision(image, IPL_BYTES) && !ipl_revision(image, IPL_BYTES - 1));
    const IplRevision *rev = rom_revision(0x4f319f43);
    assert(rev && rev->tv == PAL_TV && !rom_revision(0));
    uint32_t bss = 0x812fffe0u + rev->bs2_size;
    for (int i = 0; i < 4; ++i)
        image[0x800 + i] = bss >> (24 - 8 * i);
    assert(!ipl_revision(image, IPL_BYTES));
    memset(image + 0x804, 255, 4);
    assert(!wrap_bs2(image, IPL_BYTES, rev));
    memset(image + 0x804, 0, 4);
    assert(wrap_bs2(image, IPL_BYTES, rev));
    assert(!memcmp(image + 0xe0, (u8[]){0x81, 0x30, 0, 0}, 4));
    free(image);
    puts("SRAM checksums, editing, readback, EXI errors, IPL rejection and BS2 relocation passed");
}
