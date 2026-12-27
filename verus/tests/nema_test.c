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

    /* files */
    static uint8_t big[10000], back[10000];
    for (int i = 0; i < 10000; i++) big[i] = (uint8_t)(i % 251);
    CHECK(nema_format(now) == 0);
    CHECK(nema_create("a", now) == 0);
    CHECK(nema_create("a", now) == NEMA_ERR_EXISTS);
    CHECK(nema_create("x/y", now) == NEMA_ERR_NAME);
    CHECK(nema_write("a", big, 5000, now) == 0);
    CHECK(nema_append("a", big + 5000, 5000, now) == 0);
    CHECK(nema_mount(now) == NEMA_OK);
    CHECK(nema_read("a", 0, back, sizeof back) == 10000);
    CHECK(memcmp(big, back, 10000) == 0);
    CHECK(nema_free_blocks() == free_blocks - 3);
    CHECK(nema_write("a", big, NEMA_DISK_SIZE, now) == NEMA_ERR_FULL);
    CHECK(nema_read("a", 0, back, sizeof back) == 10000);   /* old data survives */
    CHECK(nema_mount(now) == NEMA_OK);
    CHECK(nema_remove("a") == 0);
    CHECK(nema_read("a", 0, back, 1) == NEMA_ERR_MISSING);
    CHECK(nema_free_blocks() == free_blocks);

    /* rename and copy */
    CHECK(nema_format(now) == 0);
    CHECK(nema_write("one", big, 9000, now) == 0);
    CHECK(nema_copy("one", "two", now) == 0);
    CHECK(nema_copy("one", "two", now) == NEMA_ERR_EXISTS);
    CHECK(nema_rename("two", "one") == NEMA_ERR_EXISTS);
    CHECK(nema_rename("two", "three") == 0);
    CHECK(nema_mount(now) == NEMA_OK);
    CHECK(nema_read("three", 0, back, sizeof back) == 9000);
    CHECK(memcmp(big, back, 9000) == 0);
    CHECK(nema_free_blocks() == free_blocks - 6);

    CHECK(disk_read(NEMA_BLOCKS, b) == -1);
    CHECK(disk_write(NEMA_BLOCKS, b) == -1);

    printf(fails ? "NEMA: %d FAILED\n" : "NEMA: ALL PASSED\n", fails);
    return fails != 0;
}
