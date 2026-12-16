/*
 * Copyright (c) 2026, sakumisu
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "lx_chry_nandflash.h"

#define LX_CHRY_NANDFLASH_ERASED_BYTE (0xFFU)
#define LX_CHRY_NANDFLASH_METADATA_SIZE \
    (LX_CHRY_NANDFLASH_DATA1_SIZE + LX_CHRY_NANDFLASH_DATA2_SIZE)

static int lx_chry_nandflash_range(lx_chry_nandflash_t *port, ULONG block,
                                   ULONG page, ULONG pages)
{
    return block < port->block_count && page < port->nandflash->chip->pages_per_block &&
           pages <= port->nandflash->chip->pages_per_block - page;
}

/* Keep the original two-byte reservation even with a one-byte marker. */
static uint32_t lx_chry_nandflash_reserved_bytes(const nand_chip_param_t *chip,
                                                 const nand_spare_region_t *region)
{
    uint32_t reserved = chip->bad_marker_bytes < 2U ? 2U : chip->bad_marker_bytes;

    if (region->offset >= reserved) {
        return 0U;
    }
    reserved -= region->offset;
    return reserved < region->length ? reserved : region->length;
}

/* Logical bytes 0..1 are reserved. Concatenate the remaining user regions. */
static int lx_chry_nandflash_spare_map(lx_chry_nandflash_t *port,
                                       uint8_t *logical, bool pack)
{
    const nand_chip_param_t *chip;
    nand_spare_region_t region;
    uint8_t *physical;
    uint32_t section;
    uint32_t offset;
    uint32_t length;
    uint32_t skip;
    uint32_t copied;
    int ret;

    chip = port->nandflash->chip;
    physical = port->page_buffer + chip->page_size;
    copied = 0U;
    if (!pack) {
        memset(logical, LX_CHRY_NANDFLASH_ERASED_BYTE, LX_CHRY_NANDFLASH_SPARE_SIZE);
    }
    for (section = 0U; section < chip->spare_size; section++) {
        ret = chry_nandflash_spare_get_user(port->nandflash, section, &region);
        if (ret != 0) {
            return ret;
        }
        skip = lx_chry_nandflash_reserved_bytes(chip, &region);
        offset = region.offset + skip;
        length = region.length - skip;
        if (length > LX_CHRY_NANDFLASH_METADATA_SIZE - copied) {
            length = LX_CHRY_NANDFLASH_METADATA_SIZE - copied;
        }
        if (pack) {
            memcpy(physical + offset, logical + LX_CHRY_NANDFLASH_DATA2_OFFSET + copied, length);
        } else {
            memcpy(logical + LX_CHRY_NANDFLASH_DATA2_OFFSET + copied, physical + offset, length);
        }
        copied += length;
        if (copied == LX_CHRY_NANDFLASH_METADATA_SIZE) {
            return 0;
        }
    }

    return -CHRY_SPI_ERR_RANGE;
}

static UINT lx_chry_nandflash_pages_read(LX_NAND_FLASH *nand_flash, ULONG block,
                                         ULONG page, UCHAR *main_buffer,
                                         UCHAR *spare_buffer, ULONG pages)
{
    lx_chry_nandflash_t *port;
    const nand_chip_param_t *chip;
    ULONG i;
    int ret;

    port = (lx_chry_nandflash_t *)nand_flash;
    chip = port->nandflash->chip;
    if (!lx_chry_nandflash_range(port, block, page, pages)) {
        return LX_ERROR;
    }
    for (i = 0U; i < pages; i++) {
        ret = chry_nandflash_read(port->nandflash, port->start_block + block,
                                  page + i, 0U, port->page_buffer, chip->page_size + chip->spare_size);
        if (ret != 0 && ret != -CHRY_SPI_ERR_ECC) {
            return LX_ERROR;
        }
        if (main_buffer != NULL) {
            memcpy(main_buffer + i * chip->page_size, port->page_buffer, chip->page_size);
        }
        if (spare_buffer != NULL &&
            lx_chry_nandflash_spare_map(port, spare_buffer + i * LX_CHRY_NANDFLASH_SPARE_SIZE, false) != 0) {
            return LX_ERROR;
        }
        if (ret == -CHRY_SPI_ERR_ECC) {
            return LX_NAND_ERROR_NOT_CORRECTED;
        }
    }

    return LX_SUCCESS;
}

static UINT lx_chry_nandflash_pages_write(LX_NAND_FLASH *nand_flash, ULONG block,
                                          ULONG page, UCHAR *main_buffer,
                                          UCHAR *spare_buffer, ULONG pages)
{
    lx_chry_nandflash_t *port;
    const nand_chip_param_t *chip;
    ULONG i;
    int ret;

    port = (lx_chry_nandflash_t *)nand_flash;
    chip = port->nandflash->chip;
    if (!lx_chry_nandflash_range(port, block, page, pages) ||
        (main_buffer == NULL && spare_buffer == NULL)) {
        return LX_INVALID_WRITE;
    }
    for (i = 0U; i < pages; i++) {
        if (main_buffer == NULL || spare_buffer == NULL) {
            ret = chry_nandflash_read(port->nandflash, port->start_block + block,
                                      page + i, 0U, port->page_buffer, chip->page_size + chip->spare_size);
            if (ret != 0) {
                return LX_INVALID_WRITE;
            }
        } else {
            memset(port->page_buffer, LX_CHRY_NANDFLASH_ERASED_BYTE, chip->page_size + chip->spare_size);
        }
        if (main_buffer != NULL) {
            memcpy(port->page_buffer, main_buffer + i * chip->page_size, chip->page_size);
        }
        if (spare_buffer != NULL &&
            lx_chry_nandflash_spare_map(port, spare_buffer + i * LX_CHRY_NANDFLASH_SPARE_SIZE, true) != 0) {
            return LX_INVALID_WRITE;
        }
        /* Load main and physical spare together, then execute one program. */
        ret = chry_nandflash_write(port->nandflash, port->start_block + block,
                                   page + i, 0U, port->page_buffer, chip->page_size + chip->spare_size);
        if (ret != 0) {
            return LX_INVALID_WRITE;
        }
    }

    return LX_SUCCESS;
}

static UINT lx_chry_nandflash_pages_copy(LX_NAND_FLASH *nand_flash,
                                         ULONG source_block, ULONG source_page,
                                         ULONG destination_block, ULONG destination_page,
                                         ULONG pages, UCHAR *data_buffer)
{
    lx_chry_nandflash_t *port;
    ULONG i;
    UINT status;

    port = (lx_chry_nandflash_t *)nand_flash;
    if (data_buffer == NULL || !lx_chry_nandflash_range(port, source_block, source_page, pages) ||
        !lx_chry_nandflash_range(port, destination_block, destination_page, pages)) {
        return LX_ERROR;
    }
    for (i = 0U; i < pages; i++) {
        status = lx_chry_nandflash_pages_read(nand_flash, source_block, source_page + i,
                                              data_buffer, data_buffer + port->nandflash->chip->page_size, 1U);
        if (status != LX_SUCCESS) {
            return status;
        }
        status = lx_chry_nandflash_pages_write(nand_flash, destination_block, destination_page + i,
                                               data_buffer, data_buffer + port->nandflash->chip->page_size, 1U);
        if (status != LX_SUCCESS) {
            return status;
        }
    }

    return LX_SUCCESS;
}

static UINT lx_chry_nandflash_block_erase(LX_NAND_FLASH *nand_flash, ULONG block, ULONG erase_count)
{
    lx_chry_nandflash_t *port;

    (void)erase_count;
    port = (lx_chry_nandflash_t *)nand_flash;
    if (!lx_chry_nandflash_range(port, block, 0U, 1U) ||
        chry_nandflash_erase(port->nandflash, port->start_block + block) != 0) {
        return LX_ERROR;
    }

    return LX_SUCCESS;
}

static UINT lx_chry_nandflash_page_erased_verify(LX_NAND_FLASH *nand_flash, ULONG block, ULONG page)
{
    lx_chry_nandflash_t *port;
    const nand_chip_param_t *chip;
    nand_spare_region_t region;
    uint32_t section;
    uint32_t i;
    int ret;

    port = (lx_chry_nandflash_t *)nand_flash;
    chip = port->nandflash->chip;
    if (!lx_chry_nandflash_range(port, block, page, 1U)) {
        return LX_ERROR;
    }
    ret = chry_nandflash_read(port->nandflash, port->start_block + block, page,
                              0U, port->page_buffer, chip->page_size + chip->spare_size);
    if (ret != 0 && ret != -CHRY_SPI_ERR_ECC) {
        return LX_ERROR;
    }
    for (i = 0U; i < chip->page_size; i++) {
        if (port->page_buffer[i] != LX_CHRY_NANDFLASH_ERASED_BYTE) {
            return LX_ERROR;
        }
    }
    /* ECC-owned bytes may be non-FFh even when all user bytes are erased. */
    for (section = 0U; section < chip->spare_size; section++) {
        ret = chry_nandflash_spare_get_user(port->nandflash, section, &region);
        if (ret == -CHRY_SPI_ERR_RANGE) {
            return LX_SUCCESS;
        }
        if (ret != 0) {
            return LX_ERROR;
        }
        for (i = 0U; i < region.length; i++) {
            if (port->page_buffer[chip->page_size + region.offset + i] != LX_CHRY_NANDFLASH_ERASED_BYTE) {
                return LX_ERROR;
            }
        }
    }

    return LX_ERROR;
}

static UINT lx_chry_nandflash_block_erased_verify(LX_NAND_FLASH *nand_flash, ULONG block)
{
    lx_chry_nandflash_t *port;
    ULONG page;
    UINT status;

    port = (lx_chry_nandflash_t *)nand_flash;
    for (page = 0U; page < port->nandflash->chip->pages_per_block; page++) {
        status = lx_chry_nandflash_page_erased_verify(nand_flash, block, page);
        if (status != LX_SUCCESS) {
            return status;
        }
    }

    return LX_SUCCESS;
}

static UINT lx_chry_nandflash_block_status_get(LX_NAND_FLASH *nand_flash, ULONG block, UCHAR *bad_block_flag)
{
    lx_chry_nandflash_t *port;
    const nand_chip_param_t *chip;
    uint32_t page;
    uint32_t i;
    int ret;

    port = (lx_chry_nandflash_t *)nand_flash;
    chip = port->nandflash->chip;
    if (bad_block_flag == NULL || !lx_chry_nandflash_range(port, block, 0U, 1U)) {
        return LX_ERROR;
    }
    *bad_block_flag = LX_CHRY_NANDFLASH_ERASED_BYTE;
    for (page = 0U; page < chip->bad_marker_pages; page++) {
        ret = chry_nandflash_read(port->nandflash, port->start_block + block, page, 0U,
                                  port->page_buffer, chip->page_size + chip->spare_size);
        if (ret != 0 && ret != -CHRY_SPI_ERR_ECC) {
            return LX_ERROR;
        }
        for (i = 0U; i < chip->bad_marker_bytes; i++) {
            if (port->page_buffer[chip->page_size + i] != LX_CHRY_NANDFLASH_ERASED_BYTE) {
                *bad_block_flag = port->page_buffer[chip->page_size + i];
                return LX_SUCCESS;
            }
        }
    }

    return LX_SUCCESS;
}

static UINT lx_chry_nandflash_block_status_set(LX_NAND_FLASH *nand_flash, ULONG block, UCHAR bad_block_flag)
{
    lx_chry_nandflash_t *port;
    const nand_chip_param_t *chip;
    uint32_t page;
    uint32_t i;
    int ret;

    port = (lx_chry_nandflash_t *)nand_flash;
    chip = port->nandflash->chip;
    if (!lx_chry_nandflash_range(port, block, 0U, 1U)) {
        return LX_ERROR;
    }
    for (page = 0U; page < chip->bad_marker_pages; page++) {
        ret = chry_nandflash_read(port->nandflash, port->start_block + block, page, 0U,
                                  port->page_buffer, chip->page_size + chip->spare_size);
        if (ret != 0 && ret != -CHRY_SPI_ERR_ECC) {
            return LX_ERROR;
        }
        for (i = 0U; i < chip->bad_marker_bytes; i++) {
            port->page_buffer[chip->page_size + i] &= bad_block_flag;
        }
        ret = chry_nandflash_write(port->nandflash, port->start_block + block, page, 0U,
                                   port->page_buffer, chip->page_size + chip->spare_size);
        if (ret != 0) {
            return LX_ERROR;
        }
    }

    return LX_SUCCESS;
}

static UINT lx_chry_nandflash_system_error(LX_NAND_FLASH *nand_flash, UINT error_code, ULONG block, ULONG page)
{
    (void)nand_flash;
    printf("[levelx] error %u, block %lu, page %lu\n", error_code,
           (unsigned long)block, (unsigned long)page);
    return error_code;
}

int lx_chry_nandflash_init(lx_chry_nandflash_t *port, chry_nandflash_t *nandflash,
                           uint32_t start_block, uint32_t block_count,
                           uint8_t *page_buffer, uint32_t buffer_size)
{
    const nand_chip_param_t *chip;
    nand_spare_region_t region;
    uint32_t section;
    uint32_t end;
    uint32_t user_bytes;
    int ret;

    if (port == NULL || nandflash == NULL || nandflash->chip == NULL ||
        nandflash->host == NULL || page_buffer == NULL) {
        return -CHRY_SPI_ERR_INVAL;
    }
    chip = nandflash->chip;
    if (sizeof(ULONG) != LX_CHRY_NANDFLASH_DATA1_SIZE || chip->bad_marker_bytes == 0U ||
        chip->bad_marker_bytes > chip->spare_size || chip->bad_marker_pages == 0U ||
        chip->bad_marker_pages > chip->pages_per_block ||
        chip->page_size % sizeof(ULONG) != 0U) {
        return -CHRY_SPI_ERR_INVAL;
    }
    if (start_block >= chip->block_count || block_count < 4U ||
        block_count > chip->block_count - start_block || block_count > LX_NAND_MAX_BLOCK_COUNT ||
        chip->pages_per_block < 2U || chip->pages_per_block > LX_NAND_MAX_PAGE_PER_BLOCK ||
        buffer_size < chip->page_size + chip->spare_size) {
        return -CHRY_SPI_ERR_RANGE;
    }
    end = 0U;
    user_bytes = 0U;
    for (section = 0U; section <= chip->spare_size; section++) {
        ret = chry_nandflash_spare_get_user(nandflash, section, &region);
        if (ret == -CHRY_SPI_ERR_RANGE) {
            break;
        }
        if (ret != 0) {
            return ret;
        }
        if (region.length == 0U || region.offset < end ||
            region.offset > chip->spare_size || region.length > chip->spare_size - region.offset) {
            return -CHRY_SPI_ERR_RANGE;
        }
        end = region.offset + region.length;
        user_bytes += region.length - lx_chry_nandflash_reserved_bytes(chip, &region);
    }
    if (section > chip->spare_size || user_bytes < LX_CHRY_NANDFLASH_METADATA_SIZE) {
        return -CHRY_SPI_ERR_SUPPORT;
    }

    memset(port, 0, sizeof(*port));
    port->nandflash = nandflash;
    port->start_block = start_block;
    port->block_count = block_count;
    port->page_buffer = page_buffer;
    return 0;
}

UINT lx_chry_nandflash_driver_initialize(LX_NAND_FLASH *nand_flash)
{
    lx_chry_nandflash_t *port;

    if (nand_flash == NULL) {
        return LX_ERROR;
    }
    port = (lx_chry_nandflash_t *)nand_flash;
    if (port->nandflash == NULL || port->nandflash->chip == NULL || port->page_buffer == NULL) {
        return LX_ERROR;
    }
    nand_flash->lx_nand_flash_total_blocks = port->block_count;
    nand_flash->lx_nand_flash_pages_per_block = port->nandflash->chip->pages_per_block;
    nand_flash->lx_nand_flash_bytes_per_page = port->nandflash->chip->page_size;
    nand_flash->lx_nand_flash_spare_total_length = LX_CHRY_NANDFLASH_SPARE_SIZE;
    nand_flash->lx_nand_flash_spare_data1_offset = LX_CHRY_NANDFLASH_DATA1_OFFSET;
    nand_flash->lx_nand_flash_spare_data1_length = LX_CHRY_NANDFLASH_DATA1_SIZE;
    nand_flash->lx_nand_flash_spare_data2_offset = LX_CHRY_NANDFLASH_DATA2_OFFSET;
    nand_flash->lx_nand_flash_spare_data2_length = LX_CHRY_NANDFLASH_DATA2_SIZE;
    nand_flash->lx_nand_flash_driver_pages_read = lx_chry_nandflash_pages_read;
    nand_flash->lx_nand_flash_driver_pages_write = lx_chry_nandflash_pages_write;
    nand_flash->lx_nand_flash_driver_pages_copy = lx_chry_nandflash_pages_copy;
    nand_flash->lx_nand_flash_driver_block_erase = lx_chry_nandflash_block_erase;
    nand_flash->lx_nand_flash_driver_block_erased_verify = lx_chry_nandflash_block_erased_verify;
    nand_flash->lx_nand_flash_driver_page_erased_verify = lx_chry_nandflash_page_erased_verify;
    nand_flash->lx_nand_flash_driver_block_status_get = lx_chry_nandflash_block_status_get;
    nand_flash->lx_nand_flash_driver_block_status_set = lx_chry_nandflash_block_status_set;
    nand_flash->lx_nand_flash_driver_system_error = lx_chry_nandflash_system_error;
    return LX_SUCCESS;
}
