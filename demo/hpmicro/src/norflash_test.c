/*
 * Copyright (c) 2026 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */
#include <stdio.h>
#include "board.h"
#include "chry_norflash.h"

#define NOR_TEST_START_ADDRESS (0x10000U)
#define NOR_TEST_SIZE          (512U * 1024U)
#define NOR_TEST_BUFFER_SIZE   (2048U)

chry_norflash_t g_norflash;
struct chry_spi_host spi_host;

static uint8_t write_buf[NOR_TEST_BUFFER_SIZE] __attribute__((aligned(64)));
static uint8_t read_buf[NOR_TEST_BUFFER_SIZE] __attribute__((aligned(64)));

static void norflash_test_pattern(uint32_t address, uint32_t size)
{
    uint32_t value = address + 1U;

    for (uint32_t i = 0; i < size; i++) {
        value ^= value << 13;
        value ^= value >> 17;
        value ^= value << 5;
        write_buf[i] = (uint8_t)value;
    }
}

static void norflash_test_speed(const char *operation, uint32_t bytes, uint32_t elapsed_us)
{
    if (elapsed_us == 0U) {
        printf("%s: %u bytes, elapsed < 1 us\n", operation, (unsigned)bytes);
        return;
    }

    uint32_t speed = (uint32_t)((uint64_t)bytes * 1000000U / elapsed_us / 1024U);
    printf("%s: %u bytes, %u us, %u KiB/s\n", operation,
           (unsigned)bytes, (unsigned)elapsed_us, (unsigned)speed);
}

static int norflash_test(void)
{
    uint32_t write_us = 0U;
    uint32_t read_us = 0U;
    uint32_t start;
    uint32_t address;
    uint32_t size;
    int ret;

    if (g_norflash.sector_size == 0U ||
        NOR_TEST_START_ADDRESS >= g_norflash.size ||
        NOR_TEST_SIZE > g_norflash.size - NOR_TEST_START_ADDRESS ||
        NOR_TEST_START_ADDRESS % g_norflash.sector_size != 0U ||
        NOR_TEST_SIZE % g_norflash.sector_size != 0U) {
        printf("unsupported test range or sector size\n");
        return -1;
    }

    printf("erase/write address 0x%08X, size %u bytes, buffer %u bytes\n",
           (unsigned)NOR_TEST_START_ADDRESS, (unsigned)NOR_TEST_SIZE,
           (unsigned)NOR_TEST_BUFFER_SIZE);

    ret = chry_norflash_erase(&g_norflash, NOR_TEST_START_ADDRESS, NOR_TEST_SIZE);
    if (ret != 0) {
        printf("erase failed: address 0x%08X, ret %d\n",
               (unsigned)NOR_TEST_START_ADDRESS, ret);
        return ret;
    }

    for (uint32_t offset = 0; offset < NOR_TEST_SIZE; offset += size) {
        address = NOR_TEST_START_ADDRESS + offset;
        size = NOR_TEST_SIZE - offset;
        if (size > sizeof(write_buf)) {
            size = sizeof(write_buf);
        }
        norflash_test_pattern(address, size);
        start = chry_spi_get_time_us();
        ret = chry_norflash_write(&g_norflash, address, write_buf, size);
        write_us += (uint32_t)(chry_spi_get_time_us() - start);
        if (ret != 0) {
            printf("write failed: address 0x%08X, ret %d\n", (unsigned)address, ret);
            return ret;
        }
    }
    norflash_test_speed("write", NOR_TEST_SIZE, write_us);

    for (uint32_t offset = 0; offset < NOR_TEST_SIZE; offset += size) {
        address = NOR_TEST_START_ADDRESS + offset;
        size = NOR_TEST_SIZE - offset;
        if (size > sizeof(read_buf)) {
            size = sizeof(read_buf);
        }
        start = chry_spi_get_time_us();
        ret = chry_norflash_read(&g_norflash, address, read_buf, size);
        read_us += (uint32_t)(chry_spi_get_time_us() - start);
        if (ret != 0) {
            printf("read failed: address 0x%08X, ret %d\n", (unsigned)address, ret);
            return ret;
        }
    }
    norflash_test_speed("read", NOR_TEST_SIZE, read_us);

    for (uint32_t offset = 0; offset < NOR_TEST_SIZE; offset += size) {
        address = NOR_TEST_START_ADDRESS + offset;
        size = NOR_TEST_SIZE - offset;
        if (size > sizeof(read_buf)) {
            size = sizeof(read_buf);
        }
        memset(read_buf, 0, size);
        ret = chry_norflash_read(&g_norflash, address, read_buf, size);
        if (ret != 0) {
            printf("verify read failed: address 0x%08X, ret %d\n", (unsigned)address, ret);
            return ret;
        }
        norflash_test_pattern(address, size);
        for (uint32_t i = 0; i < size; i++) {
            if (read_buf[i] != write_buf[i]) {
                printf("verify mismatch: address 0x%08X, expected %02X, got %02X\n",
                       (unsigned)(address + i), (unsigned)write_buf[i], (unsigned)read_buf[i]);
                return -1;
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

    ret = chry_norflash_init(&g_norflash, &spi_host, IOC_PAD_PB08, 20000000);
    if (ret != 0) {
        printf("NOR init failed: %d\n", ret);
        goto done;
    }

    printf("demo result: %d\n", norflash_test());

done:
    while (1) {
    }
    return 0;
}
