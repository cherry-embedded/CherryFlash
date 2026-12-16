/*
 * Copyright (c) 2026, sakumisu
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef LX_CHRY_NANDFLASH_H
#define LX_CHRY_NANDFLASH_H

#include "chry_nandflash.h"
#include "lx_api.h"

#ifndef LX_NAND_ENABLE_CONTROL_BLOCK_FOR_DRIVER_INTERFACE
#error "Enable LX_NAND_ENABLE_CONTROL_BLOCK_FOR_DRIVER_INTERFACE for LevelX and this port"
#endif

#define LX_CHRY_NANDFLASH_SPARE_SIZE   (8U)
#define LX_CHRY_NANDFLASH_DATA1_OFFSET (4U)
#define LX_CHRY_NANDFLASH_DATA1_SIZE   (4U)
#define LX_CHRY_NANDFLASH_DATA2_OFFSET (2U)
#define LX_CHRY_NANDFLASH_DATA2_SIZE   (2U)

/* Keep flash first: LevelX clears only this member during open/format.
 * The caller owns the context and staging buffer for the open lifetime.
 * Serialize calls sharing this context or the underlying NAND device.
 */
typedef struct lx_chry_nandflash {
    LX_NAND_FLASH flash;
    chry_nandflash_t *nandflash;
    uint32_t start_block;
    uint32_t block_count;
    uint8_t *page_buffer;
} lx_chry_nandflash_t;

#ifdef __cplusplus
extern "C" {
#endif

/* page_buffer must fit page_size + spare_size and meet the SPI host's DMA
 * alignment requirements. At least six writable spare bytes must remain
 * after reserving the physical bad-block marker bytes.
 */
int lx_chry_nandflash_init(lx_chry_nandflash_t *port, chry_nandflash_t *nandflash,
                           uint32_t start_block, uint32_t block_count,
                           uint8_t *page_buffer, uint32_t buffer_size);

/* Pass &port->flash and this callback to lx_nand_flash_open/format. */
UINT lx_chry_nandflash_driver_initialize(LX_NAND_FLASH *nand_flash);

#ifdef __cplusplus
}
#endif

#endif /* LX_CHRY_NANDFLASH_H */
