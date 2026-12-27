/* nema.h - the Nema filesystem. 0.2: files in the root folder. */
#ifndef NEMA_H
#define NEMA_H
#include <stdint.h>
#include "disk.h"

#define NEMA_MAGIC       0x414D454Eu   /* "NEMA" on disk */
#define NEMA_VERSION     1u
#define NEMA_MAX_ENTRIES 1024u
#define NEMA_NAME_MAX    64u           /* 63 characters plus the terminator */
#define NEMA_EXTENTS     8u            /* pieces one file or folder can have */

/* Layout: superblock | bitmap | entry table | data ... | backup superblock */
#define NEMA_SUPER_BLOCK  0u
#define NEMA_BITMAP_BLOCK 1u
#define NEMA_TABLE_BLOCK  2u
#define NEMA_ENTRY_SIZE   256u
#define NEMA_PER_BLOCK    (NEMA_BLOCK_SIZE / NEMA_ENTRY_SIZE)
#define NEMA_TABLE_BLOCKS (NEMA_MAX_ENTRIES / NEMA_PER_BLOCK)
#define NEMA_DATA_BLOCK   (NEMA_TABLE_BLOCK + NEMA_TABLE_BLOCKS)
#define NEMA_BACKUP_BLOCK (NEMA_BLOCKS - 1)

enum { NEMA_FREE = 0, NEMA_FILE = 1, NEMA_DIR = 2 };

typedef struct {
    uint32_t magic, version, block_size, total_blocks;
    uint32_t bitmap_start, table_start, data_start, backup_block;
    uint32_t max_entries, checksum;
} nema_super_t;

typedef struct { uint32_t start, count; } nema_extent_t;

typedef struct {
    char          name[NEMA_NAME_MAX];
    uint32_t      type, parent, size;
    uint32_t      created, modified;          /* packed date, see nema_stamp() */
    nema_extent_t extent[NEMA_EXTENTS];       /* a folder's data lists its contents */
    uint8_t       reserved[108];
} nema_entry_t;

_Static_assert(sizeof(nema_entry_t) == NEMA_ENTRY_SIZE, "entry size");
_Static_assert(NEMA_BLOCKS <= NEMA_BLOCK_SIZE * 8, "bitmap must fit in one block");

typedef enum {
    NEMA_UNMOUNTED = 0,
    NEMA_OK,            /* mounted */
    NEMA_FORMATTED,     /* blank disk: formatted, then mounted */
    NEMA_RECOVERED,     /* one superblock was bad and has been repaired */
    NEMA_DAMAGED        /* not blank and not valid: nothing is written */
} nema_state_t;

uint32_t     nema_stamp(int year, int month, int day, int hour, int min, int sec);
int          nema_format(uint32_t now);       /* erases the disk; 0 on success */
nema_state_t nema_mount(uint32_t now);
nema_state_t nema_state(void);
uint32_t     nema_free_blocks(void);          /* 0 unless mounted */

/* Files (root folder only for now). Errors are negative. */
enum { NEMA_ERR_STATE = -1, NEMA_ERR_NAME = -2, NEMA_ERR_EXISTS = -3,
       NEMA_ERR_MISSING = -4, NEMA_ERR_FULL = -5, NEMA_ERR_IO = -6 };

int nema_create(const char *name, uint32_t now);
/* write replaces the contents, append adds to them; both create a missing file. */
int nema_write(const char *name, const void *data, uint32_t len, uint32_t now);
int nema_append(const char *name, const void *data, uint32_t len, uint32_t now);
/* Returns the bytes copied, 0 at the end of the file. */
int nema_read(const char *name, uint32_t offset, void *out, uint32_t len);
int nema_remove(const char *name);
/* Neither overwrites: both fail with NEMA_ERR_EXISTS if 'to' is taken. */
int nema_rename(const char *from, const char *to);
int nema_copy(const char *from, const char *to, uint32_t now);
/* Start with *pos = 0. Returns 1 and fills *out per file, 0 when done. */
int nema_list(uint32_t *pos, nema_entry_t *out);

#endif
