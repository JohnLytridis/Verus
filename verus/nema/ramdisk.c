/* ramdisk.c - a "disk" made of RAM. Contents are lost on reboot. */
#include "disk.h"
#include "kstring.h"

static uint8_t ram[NEMA_DISK_SIZE];

int disk_read(uint32_t block, void *buf) {
    if (block >= NEMA_BLOCKS) return -1;
    memcpy(buf, ram + block * NEMA_BLOCK_SIZE, NEMA_BLOCK_SIZE);
    return 0;
}

int disk_write(uint32_t block, const void *buf) {
    if (block >= NEMA_BLOCKS) return -1;
    memcpy(ram + block * NEMA_BLOCK_SIZE, buf, NEMA_BLOCK_SIZE);
    return 0;
}
