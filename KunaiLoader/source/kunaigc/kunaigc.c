/*
 * kunaigc.c
 *
 *  Created on: Jul 11, 2022
 *      Author: mancloud
 */

#include "kunaigc.h"
#include "../etc/netmon.h"
#include <ogc/timesupp.h>

// variables used by the filesystem
lfs_t lfs;

// configuration of the filesystem is provided by this struct
struct lfs_config cfg = {
    // block device operations
    .read = kunai_read,
    .prog = kunai_write,
    .erase = kunai_erase,
    .sync = kunai_sync,

    // block device configuration
    .read_size = 4,
    .prog_size = W25Q80BV_PAGE_SIZE,
    .block_size = 4096,
    .block_count = 448,
    .cache_size = W25Q80BV_PAGE_SIZE * 8,
    .lookahead_size = 16,
    .block_cycles = 500,
};

// A transaction owns channel 0 only after a successful lock and select. Wait
// for the lock, because the network thread shares the channel.
static bool select_kunai(u32 speed)
{
    if (!EXI_LockEx(EXI_CHANNEL_0, EXI_DEVICE_1))
        return false;
    if (EXI_Select(EXI_CHANNEL_0, EXI_DEVICE_1, speed))
        return true;
    EXI_Unlock(EXI_CHANNEL_0);
    return false;
}

bool kunai_disable_passthrough(void)
{
    bool ok = EXI_Deselect(EXI_CHANNEL_0);
    return EXI_Unlock(EXI_CHANNEL_0) && ok;
}

static bool send_word(u32 word) { return EXI_ImmEx(EXI_CHANNEL_0, &word, sizeof(word), EXI_WRITE); }

static bool control(u32 command)
{
    if (!select_kunai(EXI_SPEED8MHZ))
        return false;
    bool ok = send_word(0xc0000000) && send_word(command << 24);
    return kunai_disable_passthrough() && ok;
}

bool kunai_disable(void) { return control(6); }
bool kunai_reenable(void) { return control(1); }

bool kunai_enable_passthrough(void)
{
    if (!select_kunai(EXI_SPEED32MHZ))
        return false;
    if (send_word(0x80000000))
        return true;
    kunai_disable_passthrough();
    return false;
}

static bool flash_command(u8 cmd, u32 addr, void *data, u32 size, u32 direction)
{
    if (!kunai_enable_passthrough())
        return false;
    bool addressed = cmd == W25Q80BV_CMD_ERASE_4K || cmd == W25Q80BV_CMD_PAGE_PROG ||
                     cmd == W25Q80BV_CMD_READ_FAST;
    bool ok = addressed ? send_word(((u32)cmd << 24) | addr)
                        : EXI_ImmEx(EXI_CHANNEL_0, &cmd, 1, EXI_WRITE);
    if (ok && cmd == W25Q80BV_CMD_READ_FAST) {
        u8 dummy;
        ok = EXI_ImmEx(EXI_CHANNEL_0, &dummy, 1, EXI_READ);
    }
    if (ok && size)
        ok = EXI_ImmEx(EXI_CHANNEL_0, data, size, direction);
    return kunai_disable_passthrough() && ok;
}

static bool modify(u8 cmd, u32 address, const void *data, u32 size)
{
    if (!flash_command(W25Q80BV_CMD_WRITE_ENABLE, 0, NULL, 0, EXI_WRITE) ||
        !flash_command(cmd, address, (void *)data, size, EXI_WRITE))
        return false;
    // Each status sample needs a fresh chip select. Allow slow sector erases.
    u64 start = gettime();
    do {
        u8 status;
        usleep(1000);
        if (!flash_command(W25Q80BV_CMD_READ_STAT1, 0, &status, 1, EXI_READ))
            return false;
        if (!(status & W25Q80BV_MASK_STAT_BUSY))
            return true;
    } while (diff_msec(start, gettime()) < 2000);
    return false;
}

uint32_t kunai_get_jedecID(void)
{
    netmon_settle();
    if (!kunai_reenable())
        return 0;
    u32 id = 0;
    bool ok = flash_command(W25Q80BV_CMD_READ_JEDEC_ID, 0, &id, sizeof(id), EXI_READ);
    return kunai_disable() && ok ? id >> 8 : 0;
}

int kunai_read(const struct lfs_config *c, lfs_block_t block, lfs_off_t off, void *buffer,
               lfs_size_t size)
{
    if (!size || !kunai_reenable())
        return LFS_ERR_IO;
    bool ok = flash_command(W25Q80BV_CMD_READ_FAST, block * c->block_size + KUNAI_OFFS + off,
                            buffer, size, EXI_READ);
    return kunai_disable() && ok ? 0 : LFS_ERR_IO;
}

int kunai_write(const struct lfs_config *c, lfs_block_t block, lfs_off_t off, const void *buffer,
                lfs_size_t size)
{
    if (!size || size % c->prog_size || !kunai_reenable())
        return LFS_ERR_IO;
    const u8 *bytes = buffer;
    u32 address = block * c->block_size + KUNAI_OFFS + off;
    for (; size; size -= c->prog_size) {
        if (!modify(W25Q80BV_CMD_PAGE_PROG, address, bytes, c->prog_size))
            break;
        bytes += c->prog_size;
        address += c->prog_size;
    }
    return kunai_disable() && !size ? 0 : LFS_ERR_IO;
}

int kunai_erase(const struct lfs_config *c, lfs_block_t block)
{
    if (!kunai_reenable())
        return LFS_ERR_IO;
    bool ok = modify(W25Q80BV_CMD_ERASE_4K, block * c->block_size + KUNAI_OFFS, NULL, 0);
    return kunai_disable() && ok ? 0 : LFS_ERR_IO;
}

int kunai_sync(const struct lfs_config *c)
{
    (void)c;
    return 0;
}

bool mount_flash(void)
{
    unsigned bits = kunai_get_jedecID() & 0xff;
    if (bits > 24 || (1u << bits) <= KUNAI_OFFS)
        return false;
    cfg.block_count = ((1u << bits) - KUNAI_OFFS) / cfg.block_size;
    return lfs_mount(&lfs, &cfg) == LFS_ERR_OK;
}
