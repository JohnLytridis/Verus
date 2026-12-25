#include "nema.h"
#include "kstring.h"

static nema_state_t state = NEMA_UNMOUNTED;
static uint8_t buf[NEMA_BLOCK_SIZE];      /* static: too big for the kernel stack */

uint32_t nema_stamp(int year, int month, int day, int hour, int min, int sec) {
    return ((uint32_t)(year - 2000) << 26) | ((uint32_t)month << 22) | ((uint32_t)day << 17) |
           ((uint32_t)hour << 12) | ((uint32_t)min << 6) | (uint32_t)sec;
}

/* FNV-1a over the superblock with its checksum field set to zero. */
static uint32_t checksum(nema_super_t s) {
    s.checksum = 0;
    const uint8_t *p = (const uint8_t *)&s;
    uint32_t h = 2166136261u;
    for (uint32_t i = 0; i < sizeof s; i++) h = (h ^ p[i]) * 16777619u;
    return h;
}

static nema_super_t make_super(void) {
    nema_super_t s = { NEMA_MAGIC, NEMA_VERSION, NEMA_BLOCK_SIZE, NEMA_BLOCKS,
                       NEMA_BITMAP_BLOCK, NEMA_TABLE_BLOCK, NEMA_DATA_BLOCK,
                       NEMA_BACKUP_BLOCK, NEMA_MAX_ENTRIES, 0 };
    s.checksum = checksum(s);
    return s;
}

static int write_super(uint32_t block) {
    nema_super_t s = make_super();
    memset(buf, 0, sizeof buf);
    memcpy(buf, &s, sizeof s);
    return disk_write(block, buf);
}

static int super_valid(uint32_t block) {
    nema_super_t s, want = make_super();
    if (disk_read(block, buf)) return 0;
    memcpy(&s, buf, sizeof s);
    return memcmp(&s, &want, sizeof s) == 0;   /* geometry and checksum must match */
}

static void set_used(uint8_t *map, uint32_t b) { map[b / 8] |= (uint8_t)(1u << (b % 8)); }
static int  is_used(const uint8_t *map, uint32_t b) { return (map[b / 8] >> (b % 8)) & 1; }

int nema_format(uint32_t now) {
    state = NEMA_UNMOUNTED;

    /* Invalidate old superblocks first, and write the new ones last, so an
     * interrupted format is never mistaken for a good filesystem. */
    memset(buf, 0, sizeof buf);
    if (disk_write(NEMA_SUPER_BLOCK, buf) || disk_write(NEMA_BACKUP_BLOCK, buf)) return -1;

    for (uint32_t b = 0; b < NEMA_DATA_BLOCK; b++) set_used(buf, b);
    set_used(buf, NEMA_BACKUP_BLOCK);
    if (disk_write(NEMA_BITMAP_BLOCK, buf)) return -1;

    memset(buf, 0, sizeof buf);
    for (uint32_t i = 1; i < NEMA_TABLE_BLOCKS; i++)
        if (disk_write(NEMA_TABLE_BLOCK + i, buf)) return -1;

    nema_entry_t root;
    memset(&root, 0, sizeof root);
    root.name[0] = '/';
    root.type = NEMA_DIR;
    root.parent = 0;                 /* the root is its own parent */
    root.created = root.modified = now;
    memcpy(buf, &root, sizeof root);
    if (disk_write(NEMA_TABLE_BLOCK, buf)) return -1;

    if (write_super(NEMA_BACKUP_BLOCK) || write_super(NEMA_SUPER_BLOCK)) return -1;
    state = NEMA_OK;
    return 0;
}

static int disk_is_blank(void) {
    for (uint32_t b = 0; b < NEMA_BLOCKS; b++) {
        if (disk_read(b, buf)) return 0;
        for (uint32_t i = 0; i < NEMA_BLOCK_SIZE; i++)
            if (buf[i]) return 0;
    }
    return 1;
}

/* The minimum that must be true before anything may be written. */
static int contents_ok(void) {
    if (disk_read(NEMA_BITMAP_BLOCK, buf)) return 0;
    for (uint32_t b = 0; b < NEMA_DATA_BLOCK; b++)
        if (!is_used(buf, b)) return 0;
    if (!is_used(buf, NEMA_BACKUP_BLOCK)) return 0;

    nema_entry_t root;
    if (disk_read(NEMA_TABLE_BLOCK, buf)) return 0;
    memcpy(&root, buf, sizeof root);
    return root.type == NEMA_DIR && root.parent == 0;
}

nema_state_t nema_mount(uint32_t now) {
    int main_ok = super_valid(NEMA_SUPER_BLOCK);
    int back_ok = super_valid(NEMA_BACKUP_BLOCK);

    if (!main_ok && !back_ok) {
        if (disk_is_blank() && nema_format(now) == 0) return state = NEMA_FORMATTED;
        return state = NEMA_DAMAGED;
    }
    if (!contents_ok()) return state = NEMA_DAMAGED;

    if (!main_ok || !back_ok) {
        if (write_super(main_ok ? NEMA_BACKUP_BLOCK : NEMA_SUPER_BLOCK))
            return state = NEMA_DAMAGED;
        return state = NEMA_RECOVERED;
    }
    return state = NEMA_OK;
}

nema_state_t nema_state(void) { return state; }

uint32_t nema_free_blocks(void) {
    if (state == NEMA_UNMOUNTED || state == NEMA_DAMAGED) return 0;
    if (disk_read(NEMA_BITMAP_BLOCK, buf)) return 0;
    uint32_t n = 0;
    for (uint32_t b = 0; b < NEMA_BLOCKS; b++) n += !is_used(buf, b);
    return n;
}
