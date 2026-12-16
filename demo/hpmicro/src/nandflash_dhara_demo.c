/*
 * Copyright (c) 2026, sakumisu
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "board.h"
#include "dhara_chry_nandflash.h"

#define DHARA_DEMO_START_BLOCK  (33U)
#define DHARA_DEMO_BLOCK_COUNT  (32U)
#define DHARA_DEMO_MAX_PAGE     (4096U)
#define DHARA_DEMO_MAX_SPARE    (256U)
#define DHARA_DEMO_SECTORS      (16U)
#define DHARA_DEMO_WRITE_PASSES (2U)
#define DHARA_DEMO_ALIGNMENT    (64U)

static chry_nandflash_t nandflash;
static struct chry_spi_host spi_host;
static dhara_chry_nandflash_t dhara;
static uint8_t page_buffer[DHARA_DEMO_MAX_PAGE + DHARA_DEMO_MAX_SPARE]
    __attribute__((aligned(DHARA_DEMO_ALIGNMENT)));
static uint8_t write_buffer[DHARA_DEMO_MAX_PAGE]
    __attribute__((aligned(DHARA_DEMO_ALIGNMENT)));
static uint8_t read_buffer[DHARA_DEMO_MAX_PAGE]
    __attribute__((aligned(DHARA_DEMO_ALIGNMENT)));

static void dhara_demo_pattern(uint32_t sector, uint32_t generation)
{
    uint32_t i;

    for (i = 0U; i < nandflash.chip->page_size; i++) {
        write_buffer[i] = (uint8_t)(sector * 17U + generation * 31U + i);
    }
}

static void dhara_demo_speed(const char *operation, uint32_t bytes, uint32_t elapsed_us)
{
    if (elapsed_us == 0U) {
        printf("%s: %u bytes, elapsed < 1 us\n", operation, (unsigned)bytes);
        return;
    }

    uint32_t speed = (uint32_t)((uint64_t)bytes * 1000000U / elapsed_us / 1024U);
    printf("%s: %u bytes, %u us, %u KiB/s\n", operation,
           (unsigned)bytes, (unsigned)elapsed_us, (unsigned)speed);
}

static struct dhara_map map;
static uint8_t map_buffer[DHARA_DEMO_MAX_PAGE];

/* DHARA_E_TOO_BAD also covers unreadable checkpoints. Only start fresh
 * when every page in every usable block is erased.
 */
static bool dhara_demo_is_blank(void)
{
    const struct dhara_nand *n = &dhara.nand;
    bool found = false;

    for (uint32_t b = 0; b < n->num_blocks; b++) {
        if (dhara_nand_is_bad(n, b)) {
            if (dhara.io_error) {
                return false;
            }
            continue;
        }
        found = true;
        for (uint32_t i = 0; i < nandflash.chip->pages_per_block; i++) {
            if (!dhara_nand_is_free(n, (b << n->log2_ppb) + i)) {
                return false;
            }
        }
    }
    return found;
}

static int dhara_demo_run(void)
{
    dhara_error_t err = DHARA_E_NONE;
    uint32_t size = nandflash.chip->page_size;
    uint32_t bytes = size * DHARA_DEMO_SECTORS;
    uint32_t start;
    uint32_t write_us = 0;
    uint32_t sector;
    uint32_t generation;

    printf("[dhara] destructive test on blocks %u..%u, sector size %u bytes\n",
           DHARA_DEMO_START_BLOCK, DHARA_DEMO_START_BLOCK + DHARA_DEMO_BLOCK_COUNT - 1U,
           (unsigned)size);
    dhara_map_init(&map, &dhara.nand, map_buffer, 4U);
    if (dhara_map_resume(&map, &err) < 0) {
        /* A blank test partition has no checkpoints. Never restart on bus errors. */
        if (dhara.io_error || err != DHARA_E_TOO_BAD || !dhara_demo_is_blank()) {
            goto fail;
        }
        printf("[dhara] no checkpoint, starting an empty test map\n");
    }
    if (dhara.io_error || dhara_map_capacity(&map) < DHARA_DEMO_SECTORS) {
        printf("[dhara] insufficient capacity or I/O failure: %d\n", dhara.io_error);
        return -1;
    }
    printf("[dhara] capacity %u sectors\n", (unsigned)dhara_map_capacity(&map));
    for (generation = 0; generation < DHARA_DEMO_WRITE_PASSES; generation++) {
        for (sector = 0; sector < DHARA_DEMO_SECTORS; sector++) {
            dhara_demo_pattern(sector, generation);
            start = chry_spi_get_time_us();
            if (dhara_map_write(&map, sector, write_buffer, &err) < 0 || dhara.io_error) {
                goto fail;
            }
            write_us += chry_spi_get_time_us() - start;
        }
        start = chry_spi_get_time_us();
        if (dhara_map_sync(&map, &err) < 0 || dhara.io_error) {
            goto fail;
        }
        write_us += chry_spi_get_time_us() - start;
    }
    dhara_demo_speed("write + sync", bytes * DHARA_DEMO_WRITE_PASSES, write_us);
    start = chry_spi_get_time_us();
    for (sector = 0; sector < DHARA_DEMO_SECTORS; sector++) {
        if (dhara_map_read(&map, sector, read_buffer, &err) < 0) {
            goto fail;
        }
    }
    dhara_demo_speed("read", bytes, chry_spi_get_time_us() - start);

    dhara_map_init(&map, &dhara.nand, map_buffer, 4U);
    if (dhara_map_resume(&map, &err) < 0 || dhara.io_error) {
        goto fail;
    }
    for (sector = 0; sector < DHARA_DEMO_SECTORS; sector++) {
        dhara_demo_pattern(sector, DHARA_DEMO_WRITE_PASSES - 1U);
        if (dhara_map_read(&map, sector, read_buffer, &err) < 0) {
            goto fail;
        }
        if (memcmp(read_buffer, write_buffer, size)) {
            printf("[dhara] verify failed at sector %u\n", (unsigned)sector);
            return -1;
        }
    }
    printf("[dhara] resume and verify passed\n");
    return 0;

fail:
    printf("[dhara] %s, io_error=%d\n", dhara_strerror(dhara.io_error ? DHARA_E_IO : err), dhara.io_error);
    return -1;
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
    if (nandflash.chip->page_size > DHARA_DEMO_MAX_PAGE ||
        nandflash.chip->spare_size > DHARA_DEMO_MAX_SPARE) {
        printf("NAND page/spare exceeds demo buffers\n");
        goto done;
    }
    ret = dhara_chry_nandflash_init(&dhara, &nandflash, DHARA_DEMO_START_BLOCK,
                                    DHARA_DEMO_BLOCK_COUNT, page_buffer, sizeof(page_buffer));
    if (ret != 0) {
        printf("Dhara port init failed: %d\n", ret);
        goto done;
    }
    printf("demo result: %d\n", dhara_demo_run());

done:
    while (1) {
    }
    return 0;
}
