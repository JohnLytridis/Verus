/* disk.h - the only way Nema touches storage. A real driver replaces ramdisk.c later. */
#ifndef NEMA_DISK_H
#define NEMA_DISK_H
#include <stdint.h>

#define NEMA_BLOCK_SIZE  4096u
#define NEMA_DISK_SIZE   (4u * 1024 * 1024)
#define NEMA_BLOCKS      (NEMA_DISK_SIZE / NEMA_BLOCK_SIZE)

/* Both copy one whole block and return 0, or -1 if the block number is out of range. */
int disk_read(uint32_t block, void *buf);
int disk_write(uint32_t block, const void *buf);

#endif
