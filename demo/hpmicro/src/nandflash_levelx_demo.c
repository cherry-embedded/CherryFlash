/*
 * Copyright (c) 2026, sakumisu
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "board.h"
#include "lx_chry_nandflash.h"

#define LEVELX_DEMO_START_BLOCK  (1U)
#define LEVELX_DEMO_BLOCK_COUNT  (32U)
#define LEVELX_DEMO_MAX_PAGE     (4096U)
#define LEVELX_DEMO_MAX_SPARE    (256U)
#define LEVELX_DEMO_SECTORS      (16U)
#define LEVELX_DEMO_WRITE_PASSES (2U)
#define LEVELX_DEMO_ALIGNMENT    (64U)

#ifndef LEVELX_DEMO_FORMAT
#define LEVELX_DEMO_FORMAT (1U)
#endif

static chry_nandflash_t nandflash;
static struct chry_spi_host spi_host;
static lx_chry_nandflash_t levelx;
static uint8_t page_buffer[LEVELX_DEMO_MAX_PAGE + LEVELX_DEMO_MAX_SPARE]
    __attribute__((aligned(LEVELX_DEMO_ALIGNMENT)));
static uint8_t write_buffer[LEVELX_DEMO_MAX_PAGE]
    __attribute__((aligned(LEVELX_DEMO_ALIGNMENT)));
static uint8_t read_buffer[LEVELX_DEMO_MAX_PAGE]
    __attribute__((aligned(LEVELX_DEMO_ALIGNMENT)));

/* LevelX allocates three tables of max(2 * blocks, page_size),
 * max(blocks, page_size), then two blocks bytes and two page/spare buffers.
 * This allocation also covers every page size up to LEVELX_DEMO_MAX_PAGE.
 */
#define LEVELX_DEMO_MEMORY_SIZE                                 \
    (7U * LEVELX_DEMO_BLOCK_COUNT + 3U * LEVELX_DEMO_MAX_PAGE + \
     2U * (LEVELX_DEMO_MAX_PAGE + LX_CHRY_NANDFLASH_SPARE_SIZE))
static ULONG levelx_memory[(LEVELX_DEMO_MEMORY_SIZE + sizeof(ULONG) - 1U) / sizeof(ULONG)]
    __attribute__((aligned(LEVELX_DEMO_ALIGNMENT)));

static void levelx_demo_pattern(uint32_t sector, uint32_t generation)
{
    uint32_t i;

    for (i = 0U; i < nandflash.chip->page_size; i++) {
        write_buffer[i] = (uint8_t)(sector * 17U + generation * 31U + i);
    }
}

static void levelx_demo_speed(const char *operation, uint32_t bytes, uint32_t elapsed_us)
{
    if (elapsed_us == 0U) {
        printf("%s: %u bytes, elapsed < 1 us\n", operation, (unsigned)bytes);
        return;
    }

    uint32_t speed = (uint32_t)((uint64_t)bytes * 1000000U / elapsed_us / 1024U);
    printf("%s: %u bytes, %u us, %u KiB/s\n", operation,
           (unsigned)bytes, (unsigned)elapsed_us, (unsigned)speed);
}

static UINT levelx_demo_verify(uint32_t generation)
{
    uint32_t sector;
    UINT status;

    for (sector = 0U; sector < LEVELX_DEMO_SECTORS; sector++) {
        levelx_demo_pattern(sector, generation);
        memset(read_buffer, 0, nandflash.chip->page_size);
        status = lx_nand_flash_sector_read(&levelx.flash, sector, read_buffer);
        if (status != LX_SUCCESS) {
            printf("verify read failed: sector %u, status %u\n", (unsigned)sector, status);
            return status;
        }
        for (uint32_t i = 0; i < nandflash.chip->page_size; i++) {
            if (read_buffer[i] != write_buffer[i]) {
                printf("verify mismatch: sector %u, offset %u, expected %02X, got %02X\n",
                       (unsigned)sector, (unsigned)i,
                       (unsigned)write_buffer[i], (unsigned)read_buffer[i]);
                return LX_ERROR;
            }
        }
    }

    return LX_SUCCESS;
}

static UINT levelx_demo_run(void)
{
    uint32_t write_us = 0U;
    uint32_t read_us = 0U;
    uint32_t start;
    uint32_t bytes = LEVELX_DEMO_SECTORS * nandflash.chip->page_size;
    uint32_t sector;
    uint32_t generation;
    UINT status;

    lx_nand_flash_initialize();
    printf("[levelx] physical blocks %u..%u, logical sector size %u bytes\n",
           (unsigned)LEVELX_DEMO_START_BLOCK,
           (unsigned)(LEVELX_DEMO_START_BLOCK + LEVELX_DEMO_BLOCK_COUNT - 1U),
           (unsigned)nandflash.chip->page_size);

#if LEVELX_DEMO_FORMAT
    printf("[levelx] formatting the selected blocks\n");
    status = lx_nand_flash_format(&levelx.flash, "cherryflash",
                                  lx_chry_nandflash_driver_initialize,
                                  levelx_memory, sizeof(levelx_memory));
    if (status != LX_SUCCESS) {
        printf("[levelx] format failed: %u\n", status);
        return status;
    }
#endif
    status = lx_nand_flash_open(&levelx.flash, "cherryflash",
                                lx_chry_nandflash_driver_initialize,
                                levelx_memory, sizeof(levelx_memory));
    if (status != LX_SUCCESS) {
        printf("[levelx] open failed: %u\n", status);
        return status;
    }
    for (generation = 0U; generation < LEVELX_DEMO_WRITE_PASSES; generation++) {
        for (sector = 0U; sector < LEVELX_DEMO_SECTORS; sector++) {
            levelx_demo_pattern(sector, generation);
            start = chry_spi_get_time_us();
            status = lx_nand_flash_sector_write(&levelx.flash, sector, write_buffer);
            write_us += (uint32_t)(chry_spi_get_time_us() - start);
            if (status != LX_SUCCESS) {
                printf("write failed: sector %u, status %u\n", (unsigned)sector, status);
                return status;
            }
        }
    }
    levelx_demo_speed("write", bytes * LEVELX_DEMO_WRITE_PASSES, write_us);

    for (sector = 0U; sector < LEVELX_DEMO_SECTORS; sector++) {
        start = chry_spi_get_time_us();
        status = lx_nand_flash_sector_read(&levelx.flash, sector, read_buffer);
        read_us += (uint32_t)(chry_spi_get_time_us() - start);
        if (status != LX_SUCCESS) {
            printf("read failed: sector %u, status %u\n", (unsigned)sector, status);
            return status;
        }
    }
    levelx_demo_speed("read", bytes, read_us);

    status = lx_nand_flash_close(&levelx.flash);
    if (status != LX_SUCCESS) {
        return status;
    }
    status = lx_nand_flash_open(&levelx.flash, "cherryflash",
                                lx_chry_nandflash_driver_initialize,
                                levelx_memory, sizeof(levelx_memory));
    if (status != LX_SUCCESS) {
        return status;
    }
    status = levelx_demo_verify(LEVELX_DEMO_WRITE_PASSES - 1U);
    if (status != LX_SUCCESS) {
        return status;
    }
    status = lx_nand_flash_close(&levelx.flash);
    if (status == LX_SUCCESS) {
        printf("verify: PASS\n");
    }
    return status;
}

int main(void)
{
    int ret;

    board_init();
    spi_host.spi_idx = 0U;
    spi_host.iomode = CHRY_SPI_IOMODE_QUAD;
    spi_host.dma_enable = true;
    ret = chry_spi_init(&spi_host);
    if (ret != 0) {
        printf("SPI init failed: %d\n", ret);
        goto done;
    }
    ret = chry_nandflash_init(&nandflash, &spi_host, IOC_PAD_PB08, 20000000);
    if (ret != 0) {
        printf("NAND init failed: %d\n", ret);
        goto done;
    }
    if (nandflash.chip->page_size > LEVELX_DEMO_MAX_PAGE ||
        nandflash.chip->spare_size > LEVELX_DEMO_MAX_SPARE) {
        printf("NAND page/spare exceeds demo buffers\n");
        goto done;
    }
    ret = lx_chry_nandflash_init(&levelx, &nandflash, LEVELX_DEMO_START_BLOCK,
                                 LEVELX_DEMO_BLOCK_COUNT, page_buffer, sizeof(page_buffer));
    if (ret != 0) {
        printf("LevelX port init failed: %d\n", ret);
        goto done;
    }
    printf("demo result: %u\n", levelx_demo_run());

done:
    while (1) {
    }
    return 0;
}
