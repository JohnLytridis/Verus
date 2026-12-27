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

static uint8_t map[NEMA_BLOCK_SIZE];      /* working copy of the bitmap */
static uint8_t tab[NEMA_BLOCK_SIZE];      /* one block of the entry table */

static int load_entry(uint32_t i, nema_entry_t *e) {
    if (disk_read(NEMA_TABLE_BLOCK + i / NEMA_PER_BLOCK, tab)) return -1;
    memcpy(e, tab + (i % NEMA_PER_BLOCK) * NEMA_ENTRY_SIZE, sizeof *e);
    return 0;
}

static int save_entry(uint32_t i, const nema_entry_t *e) {
    uint32_t block = NEMA_TABLE_BLOCK + i / NEMA_PER_BLOCK;
    if (disk_read(block, tab)) return -1;
    memcpy(tab + (i % NEMA_PER_BLOCK) * NEMA_ENTRY_SIZE, e, sizeof *e);
    return disk_write(block, tab);
}

/* Boot check: the entry table is the truth. Rebuilding the bitmap from it frees
 * blocks left over by an interrupted write. Bad or shared blocks mean damage. */
static int rebuild_bitmap(void) {
    memset(map, 0, sizeof map);
    for (uint32_t b = 0; b < NEMA_DATA_BLOCK; b++) set_used(map, b);
    set_used(map, NEMA_BACKUP_BLOCK);

    for (uint32_t i = 1; i < NEMA_MAX_ENTRIES; i++) {
        nema_entry_t e;
        if (load_entry(i, &e)) return 0;
        if (e.type == NEMA_FREE) continue;
        if (e.type != NEMA_FILE || e.parent != 0 || e.name[NEMA_NAME_MAX - 1]) return 0;
        uint64_t room = 0;
        for (uint32_t x = 0; x < NEMA_EXTENTS; x++) {
            uint32_t start = e.extent[x].start, count = e.extent[x].count;
            if (count == 0) continue;
            if (start < NEMA_DATA_BLOCK || start >= NEMA_BACKUP_BLOCK ||
                count > NEMA_BACKUP_BLOCK - start) return 0;
            for (uint32_t b = start; b < start + count; b++) {
                if (is_used(map, b)) return 0;
                set_used(map, b);
            }
            room += (uint64_t)count * NEMA_BLOCK_SIZE;
        }
        if (e.size > room) return 0;
    }
    return disk_write(NEMA_BITMAP_BLOCK, map) == 0;
}

nema_state_t nema_mount(uint32_t now) {
    int main_ok = super_valid(NEMA_SUPER_BLOCK);
    int back_ok = super_valid(NEMA_BACKUP_BLOCK);

    if (!main_ok && !back_ok) {
        if (disk_is_blank() && nema_format(now) == 0) return state = NEMA_FORMATTED;
        return state = NEMA_DAMAGED;
    }
    if (!contents_ok() || !rebuild_bitmap()) return state = NEMA_DAMAGED;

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

/* ---- files ---- */

static int mounted(void) { return state != NEMA_UNMOUNTED && state != NEMA_DAMAGED; }

static int name_ok(const char *n) {
    size_t len = strlen(n);
    if (len == 0 || len >= NEMA_NAME_MAX) return 0;
    if (!strcmp(n, ".") || !strcmp(n, "..")) return 0;
    for (size_t i = 0; i < len; i++)
        if (n[i] == '/') return 0;
    return 1;
}

/* Returns the entry number, or a negative error. */
static int find(const char *name, nema_entry_t *e) {
    if (!mounted()) return NEMA_ERR_STATE;
    if (!name_ok(name)) return NEMA_ERR_NAME;
    for (uint32_t i = 1; i < NEMA_MAX_ENTRIES; i++) {
        if (load_entry(i, e)) return NEMA_ERR_IO;
        if (e->type == NEMA_FILE && !strcmp(e->name, name)) return (int)i;
    }
    return NEMA_ERR_MISSING;
}

int nema_create(const char *name, uint32_t now) {
    nema_entry_t e;
    int i = find(name, &e);
    if (i >= 0) return NEMA_ERR_EXISTS;
    if (i != NEMA_ERR_MISSING) return i;
    for (uint32_t slot = 1; slot < NEMA_MAX_ENTRIES; slot++) {
        if (load_entry(slot, &e)) return NEMA_ERR_IO;
        if (e.type != NEMA_FREE) continue;
        memset(&e, 0, sizeof e);
        memcpy(e.name, name, strlen(name));
        e.type = NEMA_FILE;
        e.created = e.modified = now;
        return save_entry(slot, &e) ? NEMA_ERR_IO : 0;
    }
    return NEMA_ERR_FULL;
}

/* Claims free blocks for e, using at most NEMA_EXTENTS pieces. */
static int allocate(nema_entry_t *e, uint32_t blocks) {
    uint32_t x = 0;
    memset(e->extent, 0, sizeof e->extent);
    if (disk_read(NEMA_BITMAP_BLOCK, map)) return NEMA_ERR_IO;
    for (uint32_t b = NEMA_DATA_BLOCK; b < NEMA_BACKUP_BLOCK && blocks; b++) {
        if (is_used(map, b)) continue;
        if (e->extent[x].count && e->extent[x].start + e->extent[x].count != b) {
            if (++x == NEMA_EXTENTS) return NEMA_ERR_FULL;
        }
        if (!e->extent[x].count) e->extent[x].start = b;
        e->extent[x].count++;
        set_used(map, b);
        blocks--;
    }
    if (blocks) return NEMA_ERR_FULL;
    return disk_write(NEMA_BITMAP_BLOCK, map) ? NEMA_ERR_IO : 0;
}

/* Disk block holding the n-th block of a file, or 0 if it has none. */
static uint32_t file_block(const nema_entry_t *e, uint32_t n) {
    for (uint32_t x = 0; x < NEMA_EXTENTS; x++) {
        if (n < e->extent[x].count) return e->extent[x].start + n;
        n -= e->extent[x].count;
    }
    return 0;
}

/* Copy-on-write: new blocks first, then the entry, then free the old blocks.
 * Until the entry is saved, the old contents stay intact. */
static int store(const char *name, const uint8_t *data, uint32_t len, int append, uint32_t now) {
    nema_entry_t old, e;
    int i = find(name, &old);
    if (i == NEMA_ERR_MISSING) {
        int r = nema_create(name, now);
        if (r) return r;
        i = find(name, &old);
    }
    if (i < 0) return i;

    uint32_t keep = append ? old.size : 0;
    if (len > NEMA_DISK_SIZE || keep > NEMA_DISK_SIZE - len) return NEMA_ERR_FULL;
    uint32_t size = keep + len;

    e = old;
    int r = allocate(&e, (size + NEMA_BLOCK_SIZE - 1) / NEMA_BLOCK_SIZE);
    if (r) return r;

    for (uint32_t done = 0, n = 0; done < size; n++) {
        memset(buf, 0, sizeof buf);
        if (done < keep && disk_read(file_block(&old, n), buf)) return NEMA_ERR_IO;
        uint32_t end = size - done < NEMA_BLOCK_SIZE ? size : done + NEMA_BLOCK_SIZE;
        uint32_t from = done > keep ? done : keep;
        if (from < end) memcpy(buf + (from - done), data + (from - keep), end - from);
        if (disk_write(file_block(&e, n), buf)) return NEMA_ERR_IO;
        done = end;
    }

    e.size = size;
    e.modified = now;
    if (save_entry((uint32_t)i, &e)) return NEMA_ERR_IO;
    return rebuild_bitmap() ? 0 : NEMA_ERR_IO;
}

int nema_write(const char *name, const void *data, uint32_t len, uint32_t now) {
    return store(name, data, len, 0, now);
}

int nema_append(const char *name, const void *data, uint32_t len, uint32_t now) {
    return store(name, data, len, 1, now);
}

int nema_read(const char *name, uint32_t offset, void *out, uint32_t len) {
    nema_entry_t e;
    int i = find(name, &e);
    if (i < 0) return i;
    if (offset >= e.size) return 0;
    if (len > e.size - offset) len = e.size - offset;
    for (uint32_t done = 0; done < len; ) {
        uint32_t pos = offset + done, in = pos % NEMA_BLOCK_SIZE;
        uint32_t n = NEMA_BLOCK_SIZE - in;
        if (n > len - done) n = len - done;
        if (disk_read(file_block(&e, pos / NEMA_BLOCK_SIZE), buf)) return NEMA_ERR_IO;
        memcpy((uint8_t *)out + done, buf + in, n);
        done += n;
    }
    return (int)len;
}

int nema_remove(const char *name) {
    nema_entry_t e;
    int i = find(name, &e);
    if (i < 0) return i;
    memset(&e, 0, sizeof e);
    if (save_entry((uint32_t)i, &e)) return NEMA_ERR_IO;
    return rebuild_bitmap() ? 0 : NEMA_ERR_IO;
}

int nema_list(uint32_t *pos, nema_entry_t *out) {
    if (!mounted()) return 0;
    while (++*pos < NEMA_MAX_ENTRIES) {
        if (load_entry(*pos, out)) return 0;
        if (out->type == NEMA_FILE) return 1;
    }
    return 0;
}

int nema_rename(const char *from, const char *to) {
    nema_entry_t e, other;
    int j = find(to, &other);
    if (j >= 0) return NEMA_ERR_EXISTS;
    if (j != NEMA_ERR_MISSING) return j;
    int i = find(from, &e);
    if (i < 0) return i;
    memset(e.name, 0, sizeof e.name);
    memcpy(e.name, to, strlen(to));
    return save_entry((uint32_t)i, &e) ? NEMA_ERR_IO : 0;   /* one block: atomic */
}

int nema_copy(const char *from, const char *to, uint32_t now) {
    nema_entry_t src, dst;
    int i = find(from, &src);
    if (i < 0) return i;
    int r = nema_create(to, now);
    if (r) return r;
    int j = find(to, &dst);
    if (j < 0) return j;
    r = allocate(&dst, (src.size + NEMA_BLOCK_SIZE - 1) / NEMA_BLOCK_SIZE);
    for (uint32_t n = 0; !r && n * NEMA_BLOCK_SIZE < src.size; n++)
        if (disk_read(file_block(&src, n), buf) || disk_write(file_block(&dst, n), buf))
            r = NEMA_ERR_IO;
    if (!r) {
        dst.size = src.size;
        if (save_entry((uint32_t)j, &dst)) r = NEMA_ERR_IO;
    }
    if (r) nema_remove(to);                 /* don't leave an empty copy behind */
    else if (!rebuild_bitmap()) r = NEMA_ERR_IO;
    return r;
}
