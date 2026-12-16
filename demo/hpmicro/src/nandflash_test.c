/*
 * Copyright (c) 2021 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */
#include <stdio.h>
#include "board.h"
#include "chry_nandflash.h"

#define NAND_TEST_START_BLOCK  (1U)
#define NAND_TEST_BLOCK_COUNT  (4U)
#define NAND_TEST_MAX_PAGE_SIZE (2048U)

chry_nandflash_t g_nandflash;
struct chry_spi_host spi_host;

static uint8_t write_buf[NAND_TEST_MAX_PAGE_SIZE] __attribute__((aligned(64)));
static uint8_t read_buf[NAND_TEST_MAX_PAGE_SIZE] __attribute__((aligned(64)));

static void nandflash_test_pattern(uint32_t block, uint32_t page, uint32_t size)
{
    uint32_t value = (block * g_nandflash.chip->pages_per_block + page) + 1U;

    for (uint32_t i = 0; i < size; i++) {
        value ^= value << 13;
        value ^= value >> 17;
        value ^= value << 5;
        write_buf[i] = (uint8_t)value;
    }
}

static void nandflash_test_speed(const char *operation, uint32_t bytes, uint32_t elapsed_us)
{
    if (elapsed_us == 0U) {
        printf("%s: %u bytes, elapsed < 1 us\n", operation, (unsigned)bytes);
        return;
    }

    uint32_t speed = (uint32_t)((uint64_t)bytes * 1000000U / elapsed_us / 1024U);
    printf("%s: %u bytes, %u us, %u KiB/s\n", operation,
           (unsigned)bytes, (unsigned)elapsed_us, (unsigned)speed);
}

static int nandflash_test(void)
{
    const nand_chip_param_t *chip = g_nandflash.chip;
    uint32_t write_us = 0U;
    uint32_t read_us = 0U;
    uint32_t start;
    uint32_t bytes;
    int ret;

    if (chip->page_size > sizeof(write_buf) ||
        NAND_TEST_START_BLOCK >= chip->block_count ||
        NAND_TEST_BLOCK_COUNT > chip->block_count - NAND_TEST_START_BLOCK) {
        printf("unsupported test range or page size\n");
        return -1;
    }

    printf("erase/write blocks %u..%u, page size %u, pages/block %u\n",
           (unsigned)NAND_TEST_START_BLOCK,
           (unsigned)(NAND_TEST_START_BLOCK + NAND_TEST_BLOCK_COUNT - 1U),
           (unsigned)chip->page_size, (unsigned)chip->pages_per_block);

    for (uint32_t block = NAND_TEST_START_BLOCK;
         block < NAND_TEST_START_BLOCK + NAND_TEST_BLOCK_COUNT; block++) {
        ret = chry_nandflash_erase(&g_nandflash, block);
        if (ret != 0) {
            printf("erase failed: block %u, ret %d\n", (unsigned)block, ret);
            return ret;
        }
    }

    for (uint32_t block = NAND_TEST_START_BLOCK;
         block < NAND_TEST_START_BLOCK + NAND_TEST_BLOCK_COUNT; block++) {
        for (uint32_t page = 0; page < chip->pages_per_block; page++) {
            nandflash_test_pattern(block, page, chip->page_size);
            start = chry_spi_get_time_us();
            ret = chry_nandflash_write(&g_nandflash, block, page, 0U, write_buf, chip->page_size);
            write_us += (uint32_t)(chry_spi_get_time_us() - start);
            if (ret != 0) {
                printf("write failed: block %u, page %u, ret %d\n",
                       (unsigned)block, (unsigned)page, ret);
                return ret;
            }
        }
    }

    bytes = NAND_TEST_BLOCK_COUNT * chip->pages_per_block * chip->page_size;
    nandflash_test_speed("write", bytes, write_us);

    for (uint32_t block = NAND_TEST_START_BLOCK;
         block < NAND_TEST_START_BLOCK + NAND_TEST_BLOCK_COUNT; block++) {
        for (uint32_t page = 0; page < chip->pages_per_block; page++) {
            start = chry_spi_get_time_us();
            ret = chry_nandflash_read(&g_nandflash, block, page, 0U, read_buf, chip->page_size);
            read_us += (uint32_t)(chry_spi_get_time_us() - start);
            if (ret != 0) {
                printf("read failed: block %u, page %u, ret %d\n",
                       (unsigned)block, (unsigned)page, ret);
                return ret;
            }
        }
    }
    nandflash_test_speed("read", bytes, read_us);

    for (uint32_t block = NAND_TEST_START_BLOCK;
         block < NAND_TEST_START_BLOCK + NAND_TEST_BLOCK_COUNT; block++) {
        for (uint32_t page = 0; page < chip->pages_per_block; page++) {
            memset(read_buf, 0, chip->page_size);
            ret = chry_nandflash_read(&g_nandflash, block, page, 0U, read_buf, chip->page_size);
            if (ret != 0) {
                printf("verify read failed: block %u, page %u, ret %d\n",
                       (unsigned)block, (unsigned)page, ret);
                return ret;
            }
            nandflash_test_pattern(block, page, chip->page_size);
            for (uint32_t i = 0; i < chip->page_size; i++) {
                if (read_buf[i] != write_buf[i]) {
                    printf("verify mismatch: block %u, page %u, offset %u, expected %02X, got %02X\n",
                           (unsigned)block, (unsigned)page, (unsigned)i,
                           (unsigned)write_buf[i], (unsigned)read_buf[i]);
                    return -1;
                }
            }
        }
    }

    printf("verify: PASS\n");
    return 0;
}

int main(void)
{
    int ret;

    board_init();

    spi_host.spi_idx = 0;
    spi_host.iomode = CHRY_SPI_IOMODE_QUAD;
    spi_host.dma_enable = true;
    ret = chry_spi_init(&spi_host);
    if (ret != 0) {
        printf("SPI init failed: %d\n", ret);
        goto done;
    }

    ret = chry_nandflash_init(&g_nandflash, &spi_host, IOC_PAD_PB08, 20000000);
    if (ret != 0) {
        printf("NAND init failed: %d\n", ret);
        goto done;
    }

    printf("demo result: %d\n", nandflash_test());

done:
    while (1) {
    }
    return 0;
}
