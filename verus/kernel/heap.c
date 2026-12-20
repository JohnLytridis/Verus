/* heap.c - kernel heap.  See heap.h. */
#include "heap.h"
#include "pmm.h"
#include "kstring.h"
#include "irq.h"
#include "vga.h"
#include "panic.h"

#define ALIGN            16u
#if __SIZEOF_POINTER__ == 8
#define HDR              48u        /* sizeof(block_t)=40 rounded up to ALIGN: payload stays 16-aligned */
#else
#define HDR              32u        /* 32-bit host build: sizeof(block_t)=32, no padding needed */
#endif
#define MIN_PAYLOAD      16u
#define CANARY_BYTES     4u
#define BLK_USED         0xA110CA7Eu
#define BLK_FREE         0xF4EEB10Cu

#define HEAP_INITIAL_PAGES  256u                /* 1 MiB at boot                    */
#define HEAP_GROW_PAGES     256u                /* grow in steps of at least 1 MiB  */
#define HEAP_MAX_PAGES      16384u              /* hard cap: 64 MiB                 */
#define HEAP_MAX_REGIONS    32
#define MAX_REQUEST         0x40000000u         /* refuse single requests over 1 GiB */
#define FILL_ALLOC          0xCD
#define FILL_FREE           0xDD
#define PANIC_ON_CORRUPT    1                   /* damaged block list => halt        */

typedef struct block {
    uint32_t magic;                 /* BLK_USED / BLK_FREE                          */
    uint32_t size;                  /* payload bytes, multiple of 16                */
    uint32_t req;                   /* bytes the caller asked for (0 when free)     */
    uint32_t caller;                /* return address of the allocating call        */
    struct block *prev, *next;      /* address-ordered list of ALL blocks           */
    uint32_t seq;                   /* allocation sequence number                   */
    uint32_t check;                 /* checksum of the fields above (not links)     */
} block_t;

#if __SIZEOF_POINTER__ == 8
_Static_assert(sizeof(block_t) == 40, "block header layout changed: update HDR (must round up to ALIGN)");
#else
_Static_assert(sizeof(block_t) == 32, "block header layout changed (32-bit host build)");
#endif

static block_t *head;
static struct { uint32_t base, pages; } regions[HEAP_MAX_REGIONS];
static int      nregions;
static uint32_t heap_pages;
static size_t   total, used, peak;
static uint32_t n_alloc, n_free, n_err, seq_counter;
static int      quiet, corrupt;
static uint32_t initial_base;                  /* first region: heap_trim() never gives it back */

/* ---- small helpers ------------------------------------------------------ */
static inline uint8_t *payload(block_t *b) { return (uint8_t *)b + HDR; }
static inline block_t *hdr_of(void *p)     { return (block_t *)((uint8_t *)p - HDR); }
static inline uint32_t align_up(uint32_t v, uint32_t a) { return (v + a - 1) & ~(a - 1); }
static inline uint32_t need_for(size_t req) { return align_up((uint32_t)req + CANARY_BYTES, ALIGN); }

static inline uint32_t blk_sum(const block_t *b) {
    return b->magic ^ (b->size * 0x9E3779B1u) ^ (b->req * 0x85EBCA6Bu) ^ b->caller ^ b->seq
         ^ (uint32_t)(uintptr_t)b ^ 0xA5A5A5A5u;
}
static inline void blk_seal(block_t *b) { b->check = blk_sum(b); }
static inline int  blk_ok(const block_t *b) {
    return (b->magic == BLK_USED || b->magic == BLK_FREE) && b->check == blk_sum(b);
}

static inline uint32_t canary_val(const block_t *b) { return ((uint32_t)(uintptr_t)b * 2654435761u) ^ 0xC0DEFACEu; }
static void canary_write(block_t *b) { uint32_t v = canary_val(b); memcpy(payload(b) + b->req, &v, 4); }
static int  canary_ok(block_t *b)    { uint32_t v; memcpy(&v, payload(b) + b->req, 4); return v == canary_val(b); }

static int region_of(uint32_t addr) {
    for (int i = 0; i < nregions; i++)
        if (addr >= regions[i].base && addr < regions[i].base + regions[i].pages * PAGE_SIZE) return i;
    return -1;
}
static uint32_t region_end(int r) { return regions[r].base + regions[r].pages * PAGE_SIZE; }

/* ---- diagnostics -------------------------------------------------------- */
static void put_hex(uint32_t v) {
    const char *d = "0123456789ABCDEF";
    vga_print("0x");
    for (int i = 28; i >= 0; i -= 4) vga_putchar(d[(v >> i) & 0xF]);
}
static void put_dec(uint32_t v) {
    char buf[11]; int i = 10; buf[i] = 0;
    if (!v) buf[--i] = '0';
    while (v) { buf[--i] = (char)('0' + v % 10); v /= 10; }
    vga_print(&buf[i]);
}

static void heap_error(const char *msg, const void *ptr) {
    n_err++;
    if (!quiet) { vga_print("heap: "); vga_print(msg); vga_print(" at "); put_hex((uint32_t)(uintptr_t)ptr); vga_putchar('\n'); }
}

static void heap_corrupt(const char *msg, const void *ptr) {
    heap_error(msg, ptr);
    corrupt = 1;
#if PANIC_ON_CORRUPT
    kpanic("kernel heap corrupted");
#endif
}

/* ---- block list --------------------------------------------------------- */
static void list_insert(block_t *nb) {            /* keep the list sorted by address */
    if (!head || nb < head) {
        nb->prev = NULL; nb->next = head;
        if (head) head->prev = nb;
        head = nb;
        return;
    }
    block_t *c = head;
    while (c->next && c->next < nb) c = c->next;
    nb->prev = c; nb->next = c->next;
    if (c->next) c->next->prev = nb;
    c->next = nb;
}

static void list_remove(block_t *b) {
    if (b->prev) b->prev->next = b->next; else head = b->next;
    if (b->next) b->next->prev = b->prev;
}

/* Two blocks may merge only if both are free, directly adjacent, and in the
 * same region (regions are separate PMM allocations and may be returned alone). */
static int can_merge(block_t *a, block_t *b) {
    return a && b && a->next == b && a->magic == BLK_FREE && b->magic == BLK_FREE
        && payload(a) + a->size == (uint8_t *)b
        && region_of((uint32_t)(uintptr_t)a) == region_of((uint32_t)(uintptr_t)b);
}

static void merge(block_t *a, block_t *b) {       /* absorb b into a */
    a->size += HDR + b->size;
    a->next = b->next;
    if (b->next) b->next->prev = a;
    b->magic = 0; b->check = 0;
    blk_seal(a);
}

static block_t *coalesce(block_t *b) {
    if (can_merge(b, b->next)) merge(b, b->next);
    if (can_merge(b->prev, b)) { b = b->prev; merge(b, b->next); }
    return b;
}

/* Cut b so its payload is exactly `need` bytes; the remainder becomes a new free
 * block.  Returns the remainder, or NULL if it would be too small to be useful. */
static block_t *split(block_t *b, uint32_t need) {
    if (b->size < need + HDR + MIN_PAYLOAD) return NULL;
    block_t *rest = (block_t *)(payload(b) + need);
    rest->magic = BLK_FREE;
    rest->size  = b->size - need - HDR;
    rest->req = rest->caller = rest->seq = 0;
    blk_seal(rest);
    rest->prev = b; rest->next = b->next;
    if (b->next) b->next->prev = rest;
    b->next = rest;
    b->size = need;
    return rest;
}

/* ---- regions ------------------------------------------------------------ */
static void add_region(void *mem, uint32_t pages) {
    regions[nregions].base = (uint32_t)(uintptr_t)mem;
    regions[nregions].pages = pages;
    nregions++;
    heap_pages += pages;
    block_t *nb = (block_t *)mem;
    nb->magic = BLK_FREE;
    nb->size  = pages * PAGE_SIZE - HDR;
    nb->req = nb->caller = nb->seq = 0;
    blk_seal(nb);
    list_insert(nb);
    total += pages * PAGE_SIZE;
}

static int heap_grow(uint32_t need_payload) {
    if (nregions >= HEAP_MAX_REGIONS) return -1;
    uint32_t pages = (need_payload + HDR + PAGE_SIZE - 1) / PAGE_SIZE;
    uint32_t want  = pages > HEAP_GROW_PAGES ? pages : HEAP_GROW_PAGES;
    if (heap_pages + want > HEAP_MAX_PAGES) want = pages;
    if (heap_pages + want > HEAP_MAX_PAGES) return -1;
    void *mem = pmm_alloc_contiguous(want);
    if (!mem && want > pages) { want = pages; mem = pmm_alloc_contiguous(want); }
    if (!mem) return -1;
    add_region(mem, want);
    return 0;
}

int heap_init(void) {
    uint32_t f = irq_save();
    head = NULL; nregions = 0; heap_pages = 0; total = used = peak = 0;
    n_alloc = n_free = n_err = seq_counter = 0; corrupt = 0;
    int rc = -1;
    if (pmm_ready()) {
        for (uint32_t pages = HEAP_INITIAL_PAGES; pages >= 4; pages /= 2) {
            void *mem = pmm_alloc_contiguous(pages);
            if (mem) { initial_base = (uint32_t)(uintptr_t)mem; add_region(mem, pages); rc = 0; break; }
        }
    }
    irq_restore(f);
    return rc;
}

/* ---- allocation --------------------------------------------------------- */

/* A free-list walk must trust every pointer it follows; verify before using. */
static int block_sane(block_t *b) {
    int r = region_of((uint32_t)(uintptr_t)b);
    return r >= 0 && (uint32_t)(uintptr_t)b + HDR <= region_end(r) && blk_ok(b)
        && b->size >= MIN_PAYLOAD && (b->size & (ALIGN - 1)) == 0
        && (uint32_t)(uintptr_t)payload(b) + b->size <= region_end(r);
}

static block_t *find_fit(uint32_t need) {
    for (block_t *b = head; b; b = b->next) {
        if (!block_sane(b)) { heap_corrupt("damaged block header in the block list", b); return NULL; }
        if (b->magic == BLK_FREE && b->size >= need) return b;
    }
    return NULL;
}

static void track_peak(void) { if (used > peak) peak = used; }

/* Turn free block b into a used block of `n` bytes (need = need_for(n)). */
static void *commit(block_t *b, uint32_t need, size_t n, uint32_t caller, int fill) {
    split(b, need);
    b->magic  = BLK_USED;
    b->req    = (uint32_t)n;
    b->caller = caller;
    b->seq    = ++seq_counter;
    blk_seal(b);
    canary_write(b);
    used += b->size + HDR;
    n_alloc++;
    track_peak();
    if (fill) memset(payload(b), FILL_ALLOC, n);
    return payload(b);
}

static void *alloc_locked(size_t n, uint32_t caller, int fill) {
    if (n == 0 || n > MAX_REQUEST || corrupt) return NULL;
    uint32_t need = need_for(n);
    block_t *b = find_fit(need);
    if (!b && !corrupt && heap_grow(need) == 0) b = find_fit(need);
    return b ? commit(b, need, n, caller, fill) : NULL;
}

void *kmalloc(size_t n) {
    uint32_t f = irq_save();
    void *p = alloc_locked(n, (uint32_t)(uintptr_t)__builtin_return_address(0), 1);
    irq_restore(f);
    return p;
}

void *kcalloc(size_t count, size_t size) {
    if (size && count > MAX_REQUEST / size) return NULL;      /* count*size would overflow */
    size_t n = count * size;
    uint32_t f = irq_save();
    void *p = alloc_locked(n, (uint32_t)(uintptr_t)__builtin_return_address(0), 0);
    irq_restore(f);
    if (p) memset(p, 0, n);
    return p;
}

void *kmemalign(size_t align, size_t n) {
    uint32_t caller = (uint32_t)(uintptr_t)__builtin_return_address(0);
    if (align & (align - 1)) return NULL;                     /* not a power of two */
    if (align > (1u << 20)) return NULL;
    uint32_t f = irq_save();
    void *result = NULL;

    if (align <= ALIGN) {
        result = alloc_locked(n, caller, 1);
    } else if (n != 0 && n <= MAX_REQUEST && !corrupt) {
        uint32_t need = need_for(n);
        for (int attempt = 0; attempt < 2 && !result; attempt++) {
            for (block_t *b = head; b; b = b->next) {
                if (!block_sane(b)) { heap_corrupt("damaged block header in the block list", b); break; }
                if (b->magic != BLK_FREE) continue;
                uint32_t ps = (uint32_t)(uintptr_t)payload(b);
                uint32_t p = align_up(ps, (uint32_t)align);
                uint32_t lead = p - ps;
                while (lead != 0 && lead < HDR + MIN_PAYLOAD) { p += (uint32_t)align; lead = p - ps; }
                if (b->size < lead + need) continue;
                if (lead) {                      /* carve a free block in front, aligned block behind it */
                    block_t *u = (block_t *)(uintptr_t)(p - HDR);
                    u->magic = BLK_FREE;
                    u->size  = b->size - lead;
                    u->req = u->caller = u->seq = 0;
                    blk_seal(u);
                    u->prev = b; u->next = b->next;
                    if (b->next) b->next->prev = u;
                    b->next = u;
                    b->size = lead - HDR;
                    blk_seal(b);
                    b = u;
                }
                result = commit(b, need, n, caller, 1);
                break;
            }
            if (result || corrupt || attempt) break;
            if (heap_grow(need + (uint32_t)align + HDR + MIN_PAYLOAD) != 0) break;
        }
    }
    irq_restore(f);
    return result;
}

/* ---- free / realloc ----------------------------------------------------- */

/* Validate a pointer handed to kfree/krealloc; reports and returns NULL if it is bad. */
static block_t *checked_used_block(void *p) {
    if ((uint32_t)(uintptr_t)p & (ALIGN - 1)) { heap_error("pointer is misaligned, not from kmalloc", p); return NULL; }
    int r = region_of((uint32_t)(uintptr_t)p);
    if (r < 0 || (uint32_t)(uintptr_t)p < regions[r].base + HDR) { heap_error("pointer is outside the heap", p); return NULL; }
    block_t *b = hdr_of(p);
    if (!blk_ok(b) || (uint32_t)(uintptr_t)payload(b) + b->size > region_end(r) || b->size < MIN_PAYLOAD) {
        heap_error("bad pointer (damaged header, underflow, or not from kmalloc)", p);
        return NULL;
    }
    if (b->magic == BLK_FREE) { heap_error("double free", p); return NULL; }
    if (b->req + CANARY_BYTES > b->size) { heap_error("bad pointer (size fields inconsistent)", p); return NULL; }
    if (!canary_ok(b)) heap_error("buffer overflow detected (tail canary overwritten)", p);   /* block itself is intact */
    return b;
}

static void release(block_t *b) {
    used -= b->size + HDR;
    n_free++;
    memset(payload(b), FILL_FREE, b->size);
    b->magic = BLK_FREE;
    b->req = b->caller = b->seq = 0;
    blk_seal(b);
    coalesce(b);
}

void kfree(void *p) {
    if (!p) return;
    uint32_t f = irq_save();
    block_t *b = checked_used_block(p);
    if (b) release(b);
    irq_restore(f);
}

static void shrink_in_place(block_t *b, uint32_t need, size_t n) {
    uint32_t old = b->size;
    block_t *rest = split(b, need);
    if (rest) { used -= old - b->size; coalesce(rest); }
    b->req = (uint32_t)n;
    blk_seal(b);
    canary_write(b);
}

static int grow_in_place(block_t *b, uint32_t need, size_t n) {
    block_t *nx = b->next;
    if (!nx || nx->magic != BLK_FREE || !block_sane(nx)) return 0;
    if (payload(b) + b->size != (uint8_t *)nx) return 0;                 /* not directly behind b */
    if (region_of((uint32_t)(uintptr_t)b) != region_of((uint32_t)(uintptr_t)nx)) return 0;
    if (b->size + HDR + nx->size < need) return 0;                        /* still too small */

    uint32_t old = b->size;
    b->size += HDR + nx->size;                                            /* swallow the free neighbour */
    b->next = nx->next;
    if (nx->next) nx->next->prev = b;
    nx->magic = 0; nx->check = 0;
    split(b, need);                                                       /* hand back what we don't need */
    used += b->size - old;
    track_peak();
    b->req = (uint32_t)n;
    blk_seal(b);
    canary_write(b);
    return 1;
}

void *krealloc(void *p, size_t n) {
    uint32_t caller = (uint32_t)(uintptr_t)__builtin_return_address(0);
    if (!p) { uint32_t f = irq_save(); void *r = alloc_locked(n, caller, 1); irq_restore(f); return r; }
    if (n == 0) { kfree(p); return NULL; }
    if (n > MAX_REQUEST) return NULL;

    uint32_t f = irq_save();
    void *ret = NULL;
    block_t *b = checked_used_block(p);
    if (b) {
        uint32_t need = need_for(n);
        if (need <= b->size) {
            shrink_in_place(b, need, n);
            ret = p;
        } else if (grow_in_place(b, need, n)) {
            ret = p;
        } else {
            void *np = alloc_locked(n, caller, 0);
            if (np) {
                memcpy(np, p, b->req < n ? b->req : n);
                release(b);
                ret = np;
            }
        }
    }
    irq_restore(f);
    return ret;
}

/* ---- information -------------------------------------------------------- */

size_t   heap_used(void)   { return used; }
size_t   heap_total(void)  { return total; }
uint32_t heap_errors(void) { return n_err; }
void     heap_quiet(int on) { quiet = on; }

void heap_get_stats(heap_stats_t *st) {
    uint32_t f = irq_save();
    memset(st, 0, sizeof(*st));
    st->total = total; st->used = used; st->free = total - used; st->peak_used = peak;
    st->regions = (uint32_t)nregions;
    st->allocs = n_alloc; st->frees = n_free; st->errors = n_err;
    for (block_t *b = head; b; b = b->next) {
        if (!block_sane(b)) break;
        if (b->magic == BLK_USED) st->used_blocks++;
        else {
            st->free_blocks++;
            if (b->size - CANARY_BYTES > st->largest_free) st->largest_free = b->size - CANARY_BYTES;
        }
    }
    irq_restore(f);
}

int heap_check(int verbose) {
    uint32_t f = irq_save();
    int bad = 0;
#define PROBLEM(msg, ptr) do { bad++; if (verbose) { \
        vga_print("  check: "); vga_print(msg); vga_print(" at "); put_hex((uint32_t)(uintptr_t)(ptr)); vga_putchar('\n'); } } while (0)

    size_t used_sum = 0, bytes = 0;
    block_t *prev = NULL;
    for (block_t *b = head; b; b = b->next) {
        int r = region_of((uint32_t)(uintptr_t)b);
        if (r < 0 || (uint32_t)(uintptr_t)b + HDR > region_end(r)) { PROBLEM("block outside the heap regions", b); break; }
        if (!blk_ok(b))                                  { PROBLEM("header checksum mismatch", b); break; }
        if (b->size < MIN_PAYLOAD || (b->size & (ALIGN - 1)) || (uint32_t)(uintptr_t)payload(b) + b->size > region_end(r)) {
            PROBLEM("bad block size", b); break;
        }
        if (b->prev != prev) PROBLEM("prev link mismatch", b);
        if (prev && (uint8_t *)b < payload(prev) + prev->size) PROBLEM("blocks overlap or are out of order", b);
        if (prev && can_merge(prev, b)) PROBLEM("adjacent free blocks were not merged", b);
        bytes += HDR + b->size;
        if (b->magic == BLK_USED) {
            used_sum += HDR + b->size;
            if (b->req + CANARY_BYTES > b->size)  PROBLEM("inconsistent request size", b);
            else if (!canary_ok(b))               PROBLEM("tail canary overwritten (buffer overflow)", payload(b));
        }
        prev = b;
    }
    if (used_sum != used) PROBLEM("used byte count does not match the blocks", head);
    if (bytes != total)   PROBLEM("blocks do not tile the heap regions exactly", head);
#undef PROBLEM
    irq_restore(f);
    return bad;
}

size_t heap_trim(void) {
    uint32_t f = irq_save();
    size_t released = 0;
    for (int i = 0; i < nregions; ) {
        if (regions[i].base == initial_base) { i++; continue; }   /* keep the boot-time region */
        block_t *b = (block_t *)(uintptr_t)regions[i].base;
        uint32_t bytes = regions[i].pages * PAGE_SIZE;
        if (blk_ok(b) && b->magic == BLK_FREE && b->size + HDR == bytes) {
            list_remove(b);
            b->magic = 0; b->check = 0;
            if (pmm_free_contiguous((void *)(uintptr_t)regions[i].base, regions[i].pages) != 0) {
                heap_error("could not return a heap region to the page allocator", b);
                i++; continue;
            }
            total -= bytes; heap_pages -= regions[i].pages; released += bytes;
            regions[i] = regions[--nregions];                  /* order of regions does not matter */
        } else {
            i++;
        }
    }
    irq_restore(f);
    return released;
}

void heap_dump_leaks(int max) {
    uint32_t f = irq_save();
    int shown = 0, live = 0;
    for (block_t *b = head; b; b = b->next) {
        if (!block_sane(b)) { vga_print("  (block list damaged, stopping)\n"); break; }
        if (b->magic != BLK_USED) continue;
        live++;
        if (shown < max) {
            vga_print("  "); put_hex((uint32_t)(uintptr_t)payload(b));
            vga_print("  "); put_dec(b->req);
            vga_print(" bytes  #"); put_dec(b->seq);
            vga_print("  from "); put_hex(b->caller); vga_putchar('\n');
            shown++;
        }
    }
    vga_print("  live allocations: "); put_dec((uint32_t)live); vga_putchar('\n');
    irq_restore(f);
}
