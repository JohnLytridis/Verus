/* pmm.c - physical memory manager.  See pmm.h. */
#include "pmm.h"
#include "multiboot.h"
#include "kstring.h"
#include "irq.h"

#define MAX_PAGES     (1u << 20)                 /* 4 GiB of 4 KiB pages        */
#define BITMAP_WORDS  (MAX_PAGES / 32)
#define LOW_RESERVE   0x00100000u                /* first 1 MiB is never handed out */
#define FW_MAX        64                         /* memory-map entries we remember  */
#define PMM_POISON    1                          /* fill freed pages with 0xDD     */

extern uint8_t _kernel_start[], _kernel_end[];   /* linker.ld */

static uint32_t used_map[BITMAP_WORDS];          /* 1 = unavailable */
static uint32_t rsvd_map[BITMAP_WORDS];          /* 1 = reserved    */

static uint32_t ram_pages, managed_pages, free_cnt, total_pages, hint;
static uint32_t n_alloc, n_free, n_fail, n_badfree;
static int ready;

static struct { uint64_t base, len; uint32_t type; } fw[FW_MAX];
static int fw_count;

/* ---- bit helpers -------------------------------------------------------- */
static inline int  bit_get(const uint32_t *m, uint32_t p) { return (m[p >> 5] >> (p & 31)) & 1; }
static inline void bit_set(uint32_t *m, uint32_t p)       { m[p >> 5] |=  (1u << (p & 31)); }
static inline void bit_clr(uint32_t *m, uint32_t p)       { m[p >> 5] &= ~(1u << (p & 31)); }

/* Page range [first, last) covering the byte range [base, base+len), either
 * shrunk inwards (whole pages inside) or grown outwards (every page touched). */
static void page_range(uint64_t base, uint64_t len, int outward, uint32_t *first, uint32_t *last) {
    uint64_t end = base + len;
    if (end > ((uint64_t)MAX_PAGES << PAGE_SHIFT)) end = (uint64_t)MAX_PAGES << PAGE_SHIFT;
    uint64_t lo, hi;
    if (outward) { lo = base >> PAGE_SHIFT; hi = (end + PAGE_SIZE - 1) >> PAGE_SHIFT; }
    else         { lo = (base + PAGE_SIZE - 1) >> PAGE_SHIFT; hi = end >> PAGE_SHIFT; }
    if (lo > MAX_PAGES) lo = MAX_PAGES;
    if (hi > MAX_PAGES) hi = MAX_PAGES;
    if (hi < lo) hi = lo;
    *first = (uint32_t)lo; *last = (uint32_t)hi;
}

/* Firmware says this range is usable RAM. */
static void add_ram(uint64_t base, uint64_t len) {
    uint32_t a, b;
    page_range(base, len, 0, &a, &b);
    for (uint32_t p = a; p < b; p++) {
        if (!bit_get(rsvd_map, p)) continue;      /* already counted (overlapping entry) */
        bit_clr(rsvd_map, p); bit_clr(used_map, p);
        ram_pages++; managed_pages++; free_cnt++;
    }
    if (b > total_pages) total_pages = b;
}

/* Take a byte range away from the allocator for good. */
static void reserve_bytes(uint64_t base, uint64_t len) {
    uint32_t a, b;
    page_range(base, len, 1, &a, &b);
    for (uint32_t p = a; p < b; p++) {
        if (bit_get(rsvd_map, p)) continue;
        bit_set(rsvd_map, p);
        managed_pages--;
        if (!bit_get(used_map, p)) free_cnt--;      /* a free page leaves the free pool */
        bit_set(used_map, p);
    }
}

static void reserve_str(uint32_t addr) {          /* NUL-terminated string from the loader */
    if (!addr) return;
    const char *s = (const char *)addr;
    reserve_bytes(addr, (uint64_t)strlen(s) + 1);
}

/* The two big bitmaps live in .bss; if the linker script is wrong and they are
 * not inside [_kernel_start,_kernel_end) the allocator would hand out its own
 * state.  Refuse to run in that case instead of corrupting memory. */
static int kernel_range_sane(void) {
#ifdef VERUS_HOST_TEST
    return 1;
#else
    uint32_t ks = (uint32_t)_kernel_start, ke = (uint32_t)_kernel_end;
    if (ke <= ks) return 0;
    uint32_t a = (uint32_t)used_map, b = (uint32_t)rsvd_map;
    return a >= ks && a + sizeof(used_map) <= ke && b >= ks && b + sizeof(rsvd_map) <= ke;
#endif
}

int pmm_init(uint32_t magic, uint32_t mbi_addr) {
    uint32_t f = irq_save();
    int rc = PMM_OK;

    for (uint32_t i = 0; i < BITMAP_WORDS; i++) used_map[i] = rsvd_map[i] = 0xFFFFFFFFu;
    ram_pages = managed_pages = free_cnt = total_pages = hint = 0;
    n_alloc = n_free = n_fail = n_badfree = 0;
    fw_count = 0; ready = 0;

    if (magic != MULTIBOOT_BOOTLOADER_MAGIC || !mbi_addr) { rc = PMM_ERR_MAGIC; goto out; }
    if (!kernel_range_sane())                              { rc = PMM_ERR_KERNEL; goto out; }

    const multiboot_info_t *mbi = (const multiboot_info_t *)mbi_addr;

    if (mbi->flags & MB_INFO_MMAP) {
        /* pass 1: remember entries (for `memmap`) and add the usable ones */
        uint32_t p = mbi->mmap_addr, end = p + mbi->mmap_length;
        while (p + sizeof(multiboot_mmap_entry_t) <= end) {
            const multiboot_mmap_entry_t *e = (const multiboot_mmap_entry_t *)p;
            if (fw_count < FW_MAX) {
                fw[fw_count].base = e->base; fw[fw_count].len = e->len; fw[fw_count].type = e->type;
                fw_count++;
            }
            if (e->type == MB_MEM_AVAILABLE) add_ram(e->base, e->len);
            p += e->size + 4;
        }
        /* pass 2: anything the firmware marks as NOT usable wins over an overlapping RAM entry */
        p = mbi->mmap_addr;
        while (p + sizeof(multiboot_mmap_entry_t) <= end) {
            const multiboot_mmap_entry_t *e = (const multiboot_mmap_entry_t *)p;
            if (e->type != MB_MEM_AVAILABLE) reserve_bytes(e->base, e->len);
            p += e->size + 4;
        }
    } else if (mbi->flags & MB_INFO_MEMORY) {
        add_ram(LOW_RESERVE, (uint64_t)mbi->mem_upper * 1024);   /* contiguous RAM above 1 MiB */
    } else {
        rc = PMM_ERR_NOMAP; goto out;
    }

    /* never hand out the BIOS/VGA/real-mode area, and especially not page 0 */
    reserve_bytes(0, LOW_RESERVE);

    /* the kernel image (text, data, bss, stack, and these bitmaps) */
    reserve_bytes((uint32_t)_kernel_start, (uint32_t)_kernel_end - (uint32_t)_kernel_start);

    /* everything the boot loader left for us to read */
    reserve_bytes(mbi_addr, sizeof(multiboot_info_t));
    if (mbi->flags & MB_INFO_MMAP)   reserve_bytes(mbi->mmap_addr, mbi->mmap_length);
    if (mbi->flags & MB_INFO_CMDLINE) reserve_str(mbi->cmdline);
    if (mbi->flags & MB_INFO_LOADER_NAME) reserve_str(mbi->boot_loader_name);
    if ((mbi->flags & MB_INFO_MODS) && mbi->mods_count) {
        const multiboot_module_t *m = (const multiboot_module_t *)mbi->mods_addr;
        reserve_bytes(mbi->mods_addr, (uint64_t)mbi->mods_count * sizeof(multiboot_module_t));
        for (uint32_t i = 0; i < mbi->mods_count; i++) {
            if (m[i].mod_end > m[i].mod_start)
                reserve_bytes(m[i].mod_start, (uint64_t)m[i].mod_end - m[i].mod_start);
            reserve_str(m[i].string);
        }
    }
    if (mbi->flags & MB_INFO_ELF_SHDR)                       /* section header table */
        reserve_bytes(mbi->syms[2], (uint64_t)mbi->syms[0] * mbi->syms[1]);
    if (mbi->flags & MB_INFO_DRIVES) reserve_bytes(mbi->drives_addr, mbi->drives_length);
    if (mbi->flags & MB_INFO_VBE) {
        reserve_bytes(mbi->vbe_control_info, 512);
        reserve_bytes(mbi->vbe_mode_info, 256);
    }
    if ((mbi->flags & MB_INFO_FRAMEBUFFER) && mbi->fb_addr < 0x100000000ull)
        reserve_bytes(mbi->fb_addr, (uint64_t)mbi->fb_pitch * mbi->fb_height);

    hint = 0;
    ready = 1;
out:
    irq_restore(f);
    return rc;
}

int pmm_ready(void) { return ready; }

/* ---- allocation --------------------------------------------------------- */

/* First run of n free pages starting at an align-multiple page in [from, to). */
static int find_run(uint32_t from, uint32_t to, uint32_t n, uint32_t align, uint32_t *out) {
    uint32_t run = 0, start = 0;
    for (uint32_t p = from; p < to; ) {
        if ((p & 31) == 0 && used_map[p >> 5] == 0xFFFFFFFFu) { run = 0; p += 32; continue; }
        if (bit_get(used_map, p)) { run = 0; p++; continue; }
        if (run == 0) {
            if (p % align) { p++; continue; }     /* a run may only start on an aligned page */
            start = p;
        }
        if (++run == n) { *out = start; return 1; }
        p++;
    }
    return 0;
}

void *pmm_alloc_range(size_t pages, size_t align_pages, uint32_t min_addr, uint32_t max_addr) {
    if (!ready || pages == 0 || pages > free_cnt) { n_fail++; return NULL; }
    if (align_pages == 0) align_pages = 1;
    if (align_pages & (align_pages - 1)) { n_fail++; return NULL; }   /* must be a power of two */

    uint32_t f = irq_save();
    uint32_t lo = min_addr >> PAGE_SHIFT;
    uint32_t hi = max_addr ? (max_addr >> PAGE_SHIFT) : total_pages;
    if (hi > total_pages) hi = total_pages;
    if (lo < hint) lo = hint;                      /* nothing below `hint` is free */

    void *result = NULL;
    uint32_t start;
    if (hi > lo && find_run(lo, hi, (uint32_t)pages, (uint32_t)align_pages, &start)) {
        for (uint32_t i = 0; i < pages; i++) bit_set(used_map, start + i);
        free_cnt -= (uint32_t)pages;
        if (start == hint) hint = start + (uint32_t)pages;
        n_alloc++;
        result = (void *)(start << PAGE_SHIFT);
    } else {
        n_fail++;
    }
    irq_restore(f);
    return result;
}

void *pmm_alloc_contiguous(size_t pages) { return pmm_alloc_range(pages, 1, 0, 0); }
void *pmm_alloc(void)                    { return pmm_alloc_range(1, 1, 0, 0); }

void *pmm_alloc_zeroed(void) {
    void *p = pmm_alloc();
    if (p) memset(p, 0, PAGE_SIZE);
    return p;
}

/* A range may be freed only if every page in it is managed RAM and allocated. */
static int range_freeable(uint32_t first, uint32_t n) {
    if (first >= total_pages || n == 0 || n > total_pages - first) return 0;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t p = first + i;
        if (bit_get(rsvd_map, p) || !bit_get(used_map, p)) return 0;
    }
    return 1;
}

int pmm_free_contiguous(void *first_page, size_t pages) {
    uint32_t addr = (uint32_t)first_page;
    uint32_t f = irq_save();
    int rc = -1;
    if (ready && pages <= MAX_PAGES && (addr & (PAGE_SIZE - 1)) == 0 && range_freeable(addr >> PAGE_SHIFT, (uint32_t)pages)) {
        uint32_t first = addr >> PAGE_SHIFT;
        for (uint32_t i = 0; i < pages; i++) {
#if PMM_POISON
            memset((void *)((first + i) << PAGE_SHIFT), 0xDD, PAGE_SIZE);
#endif
            bit_clr(used_map, first + i);
        }
        free_cnt += (uint32_t)pages;
        if (first < hint) hint = first;
        n_free++;
        rc = 0;
    } else {
        n_badfree++;
    }
    irq_restore(f);
    return rc;
}

int pmm_free(void *page) { return pmm_free_contiguous(page, 1); }

void pmm_reserve(uint32_t base, uint32_t len) {
    if (!ready || len == 0) return;
    uint32_t f = irq_save();
    reserve_bytes(base, len);
    irq_restore(f);
}

/* ---- information -------------------------------------------------------- */

uint32_t pmm_free_pages(void)  { return free_cnt; }
uint32_t pmm_total_pages(void) { return total_pages; }

void pmm_get_stats(pmm_stats_t *s) {
    uint32_t f = irq_save();
    s->ram_pages      = ram_pages;
    s->managed_pages  = managed_pages;
    s->free_pages     = free_cnt;
    s->used_pages     = managed_pages - free_cnt;
    s->reserved_pages = ram_pages - managed_pages;
    s->highest_page   = total_pages;
    s->alloc_calls = n_alloc; s->free_calls = n_free;
    s->failed_allocs = n_fail; s->bad_frees = n_badfree;
    irq_restore(f);
}

int pmm_is_free(uint32_t addr) {
    uint32_t p = addr >> PAGE_SHIFT;
    return p < MAX_PAGES && !bit_get(used_map, p);
}

int pmm_is_reserved(uint32_t addr) {
    uint32_t p = addr >> PAGE_SHIFT;
    return p >= MAX_PAGES || bit_get(rsvd_map, p);
}

int pmm_check(void) {
    uint32_t f = irq_save();
    uint32_t free_real = 0, managed_real = 0;
    int bad = 0;
    for (uint32_t p = 0; p < MAX_PAGES; p++) {
        int r = bit_get(rsvd_map, p), u = bit_get(used_map, p);
        if (!r) managed_real++;
        if (!r && !u) free_real++;
        if (r && !u) bad++;                         /* a reserved page must never look free */
    }
    if (free_real != free_cnt) bad++;
    if (managed_real != managed_pages) bad++;
    if (free_cnt > managed_pages || managed_pages > ram_pages) bad++;
    irq_restore(f);
    return bad;
}

int pmm_fw_region_count(void) { return fw_count; }

int pmm_fw_region(int i, uint64_t *base, uint64_t *len, uint32_t *type) {
    if (i < 0 || i >= fw_count) return -1;
    *base = fw[i].base; *len = fw[i].len; *type = fw[i].type;
    return 0;
}

void pmm_kernel_range(uint32_t *start, uint32_t *end) {
    *start = (uint32_t)_kernel_start;
    *end   = (uint32_t)_kernel_end;
}
