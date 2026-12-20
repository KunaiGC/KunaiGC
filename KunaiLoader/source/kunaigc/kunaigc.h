/*
 * kunaigc.h
 *
 *  Created on: Jul 11, 2022
 *      Author: mancloud
 */

#ifndef KUNAIGC_H_
#define KUNAIGC_H_

#include <gccore.h>
#include <unistd.h>

#include "../spiflash/spiflash.h"
#include "../lfs/lfs.h"

bool mount_flash(void);
extern lfs_t lfs;
extern lfs_file_t lfs_file;
extern struct lfs_config cfg;

#define KUNAI_OFFS (256 * 1024) // first 256 KiB are reserved for loader + recovery

bool kunai_disable_passthrough(void);
bool kunai_enable_passthrough(void);
uint32_t kunai_get_jedecID(void);

int kunai_read(const struct lfs_config *c, lfs_block_t block, lfs_off_t off, void *buffer,
               lfs_size_t size);
int kunai_write(const struct lfs_config *c, lfs_block_t block, lfs_off_t off, const void *buffer,
                lfs_size_t size);
int kunai_erase(const struct lfs_config *c, lfs_block_t block);
int kunai_sync(const struct lfs_config *c);

bool kunai_disable(void);
bool kunai_reenable(void);

#endif /* KUNAIGC_H_ */
