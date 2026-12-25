/* Runs on the host (Linux or macOS): make nema-test */
#include <stdio.h>
#include <string.h>
#include "../nema/nema.h"

static int fails;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); fails++; } } while (0)

static void smash(uint32_t block) {
    uint8_t b[NEMA_BLOCK_SIZE];
    memset(b, 0xAB, sizeof b);
    disk_write(block, b);
}

int main(void) {
    uint32_t now = nema_stamp(2026, 12, 25, 12, 0, 0);
    uint32_t free_blocks = NEMA_BLOCKS - NEMA_DATA_BLOCK - 1;
    uint8_t b[NEMA_BLOCK_SIZE];

    CHECK(nema_free_blocks() == 0);
    CHECK(nema_mount(now) == NEMA_FORMATTED);         /* blank disk */
    CHECK(nema_free_blocks() == free_blocks);
    CHECK(nema_mount(now) == NEMA_OK);

    smash(NEMA_SUPER_BLOCK);                          /* main superblock lost */
    CHECK(nema_mount(now) == NEMA_RECOVERED);
    CHECK(nema_mount(now) == NEMA_OK);
    smash(NEMA_BACKUP_BLOCK);
    CHECK(nema_mount(now) == NEMA_RECOVERED);

    smash(NEMA_SUPER_BLOCK); smash(NEMA_BACKUP_BLOCK);/* both lost: don't touch */
    CHECK(nema_mount(now) == NEMA_DAMAGED);
    disk_read(NEMA_SUPER_BLOCK, b);
    CHECK(b[0] == 0xAB);
    CHECK(nema_free_blocks() == 0);

    CHECK(nema_format(now) == 0);
    smash(NEMA_BITMAP_BLOCK);
    memset(b, 0, sizeof b); disk_write(NEMA_BITMAP_BLOCK, b);
    CHECK(nema_mount(now) == NEMA_DAMAGED);           /* bad bitmap */

    CHECK(disk_read(NEMA_BLOCKS, b) == -1);
    CHECK(disk_write(NEMA_BLOCKS, b) == -1);

    printf(fails ? "NEMA: %d FAILED\n" : "NEMA: ALL PASSED\n", fails);
    return fails != 0;
}
