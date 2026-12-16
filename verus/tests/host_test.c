/* host_test.c - runs the real pmm.c / heap.c / kstring.c as an ordinary 32-bit Linux
 * program, with a fake Multiboot memory map, and hammers them.
 *
 * Build and run:   make -C .. test        (or see tests/run.sh)
 * It needs no libc: it talks to Linux with raw int 0x80 system calls.            */
#include <stdint.h>
#include <stddef.h>
#include "../kernel/multiboot.h"
#include "../kernel/pmm.h"
#include "../kernel/heap.h"
#include "../kernel/kstring.h"

/* ---- tiny runtime ------------------------------------------------------- */
static long sys6(long n, long a, long b, long c, long d, long e, long f) {
    long r;
    __asm__ volatile ("push %%ebp; mov %7, %%ebp; int $0x80; pop %%ebp"
                      : "=a"(r) : "a"(n), "b"(a), "c"(b), "d"(c), "S"(d), "D"(e), "m"(f) : "memory");
    return r;
}
static void sys_exit(int code) { sys6(1, code, 0, 0, 0, 0, 0); for (;;) {} }
static void out(const char *s) { sys6(4, 1, (long)s, (long)strlen(s), 0, 0, 0); }
void vga_print(const char *s) { out(s); }
void vga_putchar(char c) { char b[2] = { c, 0 }; out(b); }
void vga_set_color(unsigned char c) { (void)c; }
void kpanic(const char *m) { out("\n*** kpanic: "); out(m); out("\n"); sys_exit(3); }

static void dec(uint32_t v) { char b[11]; int i = 10; b[i] = 0; if (!v) b[--i] = '0'; while (v) { b[--i] = '0' + v % 10; v /= 10; } out(&b[i]); }

static int failures, checks;
#define CHECK(cond, name) do { checks++; if (!(cond)) { failures++; out("  FAIL  "); out(name); out("  (line "); dec(__LINE__); out(")\n"); } } while (0)

static uint32_t rng_state = 0x1234ABCDu;
static uint32_t rnd(void) { rng_state ^= rng_state << 13; rng_state ^= rng_state >> 17; rng_state ^= rng_state << 5; return rng_state; }

/* ---- fake machine ------------------------------------------------------- */
#define RAM_BASE 0x00100000u
#define RAM_LEN  0x04000000u                  /* 64 MiB */
#define RAM_END  (RAM_BASE + RAM_LEN)
#define MOD_START 0x02000000u
#define MOD_END   0x02010000u                 /* 16 pages */
#define HOLE_START 0x01000000u
#define HOLE_END   0x01100000u                /* 256 pages, type 2 inside the RAM entry */
#define ACPI_START 0x03F00000u
#define ACPI_END   0x04000000u                /* 256 pages, type 3 */
#define FB_START   0x02800000u
#define FB_BYTES   0x00010000u                /* 16 pages (pitch 8192 x height 8) */

static struct { multiboot_mmap_entry_t e[5]; } __attribute__((packed)) fake_map;
static multiboot_module_t fake_mod;
static multiboot_info_t fake_mbi;

static void build_machine(void) {
    long p = sys6(192, RAM_BASE, RAM_LEN, 3, 0x22 | 0x100000, -1, 0);      /* mmap2, MAP_FIXED_NOREPLACE */
    if (p != (long)RAM_BASE) { out("cannot map fake RAM\n"); sys_exit(2); }
    struct { uint64_t b, l; uint32_t t; } m[5] = {
        { 0x0,        0x9FC00,           MB_MEM_AVAILABLE },
        { 0x9FC00,    0x60400,           MB_MEM_RESERVED  },
        { RAM_BASE,   RAM_LEN,           MB_MEM_AVAILABLE },
        { HOLE_START, HOLE_END - HOLE_START, MB_MEM_RESERVED },
        { ACPI_START, ACPI_END - ACPI_START, MB_MEM_ACPI_RECLAIMABLE },
    };
    for (int i = 0; i < 5; i++) { fake_map.e[i].size = 20; fake_map.e[i].base = m[i].b; fake_map.e[i].len = m[i].l; fake_map.e[i].type = m[i].t; }
    fake_mod.mod_start = MOD_START; fake_mod.mod_end = MOD_END; fake_mod.string = (uint32_t)"test module"; fake_mod.reserved = 0;
    fake_mbi.flags = MB_INFO_MEMORY | MB_INFO_MMAP | MB_INFO_MODS | MB_INFO_FRAMEBUFFER;
    fake_mbi.mem_lower = 639; fake_mbi.mem_upper = RAM_LEN / 1024;
    fake_mbi.mmap_addr = (uint32_t)&fake_map; fake_mbi.mmap_length = sizeof(fake_map);
    fake_mbi.mods_count = 1; fake_mbi.mods_addr = (uint32_t)&fake_mod;
    fake_mbi.fb_addr = FB_START; fake_mbi.fb_pitch = 8192; fake_mbi.fb_height = 8;
}

static int forbidden(uint32_t a) {            /* addresses the allocator must never hand out */
    extern uint8_t _kernel_start[], _kernel_end[];
    if (a < 0x100000u || a >= RAM_END) return 1;
    if (a >= (uint32_t)_kernel_start && a < (uint32_t)_kernel_end) return 1;
    if (a >= MOD_START && a < MOD_END) return 1;
    if (a >= HOLE_START && a < HOLE_END) return 1;
    if (a >= ACPI_START && a < ACPI_END) return 1;
    if (a >= FB_START && a < FB_START + FB_BYTES) return 1;
    return 0;
}

/* ---- PMM tests ---------------------------------------------------------- */
#define MAXP 16384
static uint32_t pages_got[MAXP];
static uint8_t  seen[(RAM_END >> 12) / 8 + 1];

static uint32_t expected_free;

static void test_pmm(void) {
    out("PMM\n");
    CHECK(pmm_init(0x12345678u, (uint32_t)&fake_mbi) == PMM_ERR_MAGIC, "rejects a wrong Multiboot magic");
    CHECK(pmm_alloc() == NULL, "no allocation before a successful init");
    CHECK(pmm_init(MULTIBOOT_BOOTLOADER_MAGIC, (uint32_t)&fake_mbi) == PMM_OK, "init succeeds");

    expected_free = (RAM_LEN >> 12) - 16 /*kernel*/ - 16 /*module*/ - 256 /*hole*/ - 256 /*acpi*/ - 16 /*fb*/;
    pmm_stats_t st; pmm_get_stats(&st);
    CHECK(st.free_pages == expected_free, "free page count matches the memory map");
    CHECK(st.managed_pages == expected_free, "managed == free right after init");
    CHECK(st.used_pages == 0, "nothing allocated yet");
    CHECK(pmm_check() == 0, "bitmaps consistent after init");
    CHECK(pmm_fw_region_count() == 5, "firmware map was recorded");

    /* exhaust all memory, verify nothing forbidden / duplicate / overlapping is returned */
    uint32_t n = 0; int ok_addr = 1, ok_dup = 1;
    for (;;) {
        void *p = pmm_alloc();
        if (!p) break;
        uint32_t a = (uint32_t)p;
        if (a & 0xFFF || forbidden(a)) ok_addr = 0;
        uint32_t pg = a >> 12;
        if (seen[pg >> 3] & (1 << (pg & 7))) ok_dup = 0;
        seen[pg >> 3] |= 1 << (pg & 7);
        if (n < MAXP) pages_got[n] = a;
        for (int i = 0; i < 1024; i++) ((uint32_t *)p)[i] = a ^ i;      /* touch every word: proves the RAM is really there */
        n++;
    }
    CHECK(n == expected_free, "allocated exactly the number of free pages");
    CHECK(ok_addr, "every page is aligned, inside RAM and outside kernel/module/hole/ACPI/framebuffer");
    CHECK(ok_dup, "no page handed out twice");
    CHECK(pmm_free_pages() == 0, "free count is 0 when exhausted");
    CHECK(pmm_check() == 0, "bitmaps consistent when exhausted");
    CHECK(pmm_alloc_contiguous(4) == NULL, "contiguous alloc fails when exhausted");

    int intact = 1;
    for (uint32_t i = 0; i < n && i < MAXP; i++) { uint32_t *p = (uint32_t *)pages_got[i]; for (int k = 0; k < 1024; k++) if (p[k] != (pages_got[i] ^ k)) intact = 0; }
    CHECK(intact, "page contents survived (no overlap with allocator state)");

    /* free every other page: single allocs work, 2-page runs must not exist */
    for (uint32_t i = 0; i < n; i += 2) CHECK(pmm_free((void *)pages_got[i]) == 0, "free page");
    CHECK(pmm_alloc_contiguous(2) == NULL, "no 2-page run in a perfectly fragmented map");
    void *one = pmm_alloc();
    CHECK(one != NULL, "single page available again");
    pmm_free(one);
    for (uint32_t i = 1; i < n; i += 2) pmm_free((void *)pages_got[i]);
    CHECK(pmm_free_pages() == expected_free, "everything freed, count restored");
    CHECK(pmm_check() == 0, "bitmaps consistent after freeing everything");
    for (uint32_t i = 0; i < 4; i++) { uint32_t *p = (uint32_t *)pages_got[i]; CHECK(p[10] == 0xDDDDDDDDu, "freed pages are poisoned with 0xDD"); }
    memset(seen, 0, sizeof(seen));

    /* refusing bad frees */
    uint32_t bf = pmm_free_pages();
    pmm_stats_t s0; pmm_get_stats(&s0);
    CHECK(pmm_free((void *)0x100000) == -1, "kernel page cannot be freed");
    CHECK(pmm_free((void *)HOLE_START) == -1, "firmware-reserved page cannot be freed");
    CHECK(pmm_free((void *)FB_START) == -1, "framebuffer page cannot be freed");
    CHECK(pmm_free((void *)0x0) == -1, "page 0 cannot be freed");
    CHECK(pmm_free((void *)(RAM_END + 0x1000)) == -1, "address beyond RAM cannot be freed");
    CHECK(pmm_free((void *)0x1234) == -1, "misaligned address rejected");
    CHECK(pmm_free((void *)0x200000) == -1, "freeing a page that was never allocated is rejected");
    void *pg = pmm_alloc();
    CHECK(pmm_free(pg) == 0 && pmm_free(pg) == -1, "double free rejected");
    CHECK(pmm_free_contiguous(NULL, 4) == -1, "free of NULL run rejected");
    CHECK(pmm_free_pages() == bf, "bad frees did not change the free count");
    pmm_stats_t s1; pmm_get_stats(&s1);
    CHECK(s1.bad_frees >= s0.bad_frees + 9, "bad frees were counted");
    CHECK(pmm_check() == 0, "bitmaps consistent after bad frees");

    /* contiguous / aligned / ranged */
    uint8_t *run = pmm_alloc_contiguous(32);
    CHECK(run != NULL, "32 contiguous pages");
    int clean = 1; for (int i = 0; i < 32; i++) if (!forbidden((uint32_t)run + i * 4096) == 0) clean = 0;
    CHECK(clean, "contiguous run avoids reserved ranges");
    CHECK(pmm_free_contiguous(run, 32) == 0, "free the 32-page run");
    void *al = pmm_alloc_range(8, 256, 0, 0);
    CHECK(al && ((uint32_t)al & (256 * 4096 - 1)) == 0, "run aligned to 1 MiB");
    pmm_free_contiguous(al, 8);
    void *dma = pmm_alloc_range(16, 16, 0, PMM_DMA_LIMIT);
    CHECK(dma && (uint32_t)dma + 16 * 4096 <= PMM_DMA_LIMIT && ((uint32_t)dma & 0xFFFF) == 0, "DMA buffer below 16 MiB, 64 KiB aligned");
    pmm_free_contiguous(dma, 16);
    void *hi = pmm_alloc_range(4, 1, 0x3000000, 0);
    CHECK(hi && (uint32_t)hi >= 0x3000000, "min_addr honoured");
    pmm_free_contiguous(hi, 4);
    CHECK(pmm_alloc_range(4, 3, 0, 0) == NULL, "non power-of-two alignment rejected");
    CHECK(pmm_alloc_range(0, 1, 0, 0) == NULL, "zero pages rejected");
    CHECK(pmm_alloc_contiguous(MAXP + 1) == NULL, "more pages than exist rejected");
    uint32_t *z = pmm_alloc_zeroed();
    int zero = 1; for (int i = 0; i < 1024; i++) if (z[i]) zero = 0;
    CHECK(zero, "pmm_alloc_zeroed returns a zero page");
    pmm_free(z);

    /* runtime reservation */
    uint32_t before = pmm_free_pages();
    pmm_reserve(0x3000000, 8 * 4096);
    CHECK(pmm_free_pages() == before - 8, "pmm_reserve withdraws free pages");
    CHECK(pmm_free((void *)0x3000000) == -1, "reserved page cannot be freed");
    CHECK(pmm_check() == 0, "bitmaps consistent after pmm_reserve");
    expected_free -= 8;
}

/* ---- heap tests --------------------------------------------------------- */
#define SLOTS 256
static struct { uint8_t *p; uint32_t n; uint8_t pat; } slot[SLOTS];

static void fill(uint8_t *p, uint32_t n, uint8_t pat) { for (uint32_t i = 0; i < n; i++) p[i] = (uint8_t)(pat + i); }
static int  verify(uint8_t *p, uint32_t n, uint8_t pat) { for (uint32_t i = 0; i < n; i++) if (p[i] != (uint8_t)(pat + i)) return 0; return 1; }

static uint32_t rnd_size(void) {
    uint32_t r = rnd() % 100;
    if (r < 60) return 1 + rnd() % 64;
    if (r < 90) return 1 + rnd() % 2000;
    if (r < 99) return 1 + rnd() % 30000;
    return 100000 + rnd() % 200000;
}

static int all_slots_intact(void) {
    for (int i = 0; i < SLOTS; i++) if (slot[i].p && !verify(slot[i].p, slot[i].n, slot[i].pat)) return 0;
    return 1;
}

static void test_heap(void) {
    out("Heap\n");
    CHECK(heap_init() == 0, "heap_init");
    heap_stats_t hs; heap_get_stats(&hs);
    CHECK(hs.total == 256 * 4096 && hs.used == 0 && hs.regions == 1 && hs.free_blocks == 1, "fresh heap is one free 1 MiB block");
    CHECK(heap_check(1) == 0, "fresh heap is consistent");
    uint32_t free_after_init = pmm_free_pages();

    /* basics */
    CHECK(kmalloc(0) == NULL, "kmalloc(0) is NULL");
    CHECK(kmalloc(0x7FFFFFFF) == NULL, "absurd request refused (no integer wrap-around)");
    CHECK(kmalloc((size_t)-1) == NULL, "kmalloc(SIZE_MAX) refused");
    CHECK(kcalloc(0x10000, 0x10000) == NULL, "kcalloc overflow refused");
    CHECK(kcalloc(0, 5) == NULL, "kcalloc(0,n) is NULL");
    uint8_t *a = kmalloc(100), *b = kmalloc(5000), *c = kmalloc(32);
    CHECK(a && b && c && ((uint32_t)a & 15) == 0 && ((uint32_t)b & 15) == 0 && ((uint32_t)c & 15) == 0, "aligned allocations");
    CHECK(a[0] == 0xCD && a[99] == 0xCD, "fresh memory is filled with 0xCD");
    fill(a, 100, 1); fill(b, 5000, 2); fill(c, 32, 3);
    CHECK(verify(a, 100, 1) && verify(b, 5000, 2) && verify(c, 32, 3), "blocks do not overlap");
    kfree(b);
    CHECK(b[100] == 0xDD, "freed memory is poisoned with 0xDD");
    uint8_t *d = kmalloc(200);
    CHECK(d == b, "freed hole is reused (first fit)");
    kfree(d); kfree(a); kfree(c);
    CHECK(heap_used() == 0, "heap_used back to 0");
    CHECK(heap_check(1) == 0, "consistent after basic use");
    heap_get_stats(&hs);
    CHECK(hs.free_blocks == 1, "everything coalesced back into one block");
    uint8_t *big = kmalloc(heap_total() - 64);
    CHECK(big != NULL, "one allocation can use (nearly) the whole heap");
    kfree(big);

    /* calloc / realloc */
    uint8_t *z = kcalloc(64, 4);
    int zero = 1; for (int i = 0; i < 256; i++) if (z[i]) zero = 0;
    CHECK(zero, "kcalloc zeroes memory");
    fill(z, 256, 7);
    z = krealloc(z, 4096);
    CHECK(z && verify(z, 256, 7), "krealloc grow keeps the data");
    z = krealloc(z, 64);
    CHECK(z && verify(z, 64, 7), "krealloc shrink keeps the data");
    CHECK(krealloc(z, 0) == NULL, "krealloc(p,0) frees");
    void *ra = krealloc(NULL, 50);
    CHECK(ra != NULL, "krealloc(NULL,n) allocates");
    kfree(ra);
    /* in-place growth: allocate two neighbours, free the second, grow the first */
    uint8_t *g1 = kmalloc(64), *g2 = kmalloc(64), *g3 = kmalloc(64);
    fill(g1, 64, 9);
    kfree(g2);
    uint8_t *g1b = krealloc(g1, 100);
    CHECK(g1b == g1 && verify(g1b, 64, 9), "krealloc grows in place into a free neighbour");
    kfree(g1b); kfree(g3);

    /* aligned allocations */
    int al_ok = 1;
    static const uint32_t aligns[] = { 16, 32, 64, 128, 256, 4096, 65536, 1u << 20 };
    for (unsigned i = 0; i < sizeof(aligns) / sizeof(aligns[0]); i++) {
        for (int k = 0; k < 4; k++) {
            uint8_t *p = kmemalign(aligns[i], 1 + rnd() % 3000);
            if (!p || ((uint32_t)p & (aligns[i] - 1))) al_ok = 0;
            else { fill(p, 8, 1); kfree(p); }
        }
    }
    CHECK(al_ok, "kmemalign honours alignments up to 1 MiB");
    CHECK(kmemalign(3, 10) == NULL, "kmemalign rejects non power-of-two");
    CHECK(heap_check(1) == 0, "consistent after kmemalign");

    /* growth beyond the first region and trim */
    uint32_t pmm_before = pmm_free_pages();
    uint8_t *huge = kmalloc(3u << 20);
    CHECK(huge != NULL, "3 MiB allocation forces the heap to grow");
    heap_get_stats(&hs);
    CHECK(hs.regions >= 2, "second region was added");
    memset(huge, 0x5A, 3u << 20);
    kfree(huge);
    CHECK(heap_check(1) == 0, "consistent after growth");
    size_t rel = heap_trim();
    CHECK(rel >= (3u << 20), "heap_trim returned the big region");
    CHECK(pmm_free_pages() == pmm_before - 0 || pmm_free_pages() > pmm_before - 1, "pages went back to the PMM");
    CHECK(pmm_free_pages() == free_after_init, "PMM free count is exactly back to its post-init value");
    CHECK(heap_check(1) == 0, "consistent after trim");
    CHECK(pmm_check() == 0, "PMM consistent after trim");

    /* the big one: randomised stress with content verification */
    rng_state = 0xC0FFEE11u;
    for (int i = 0; i < SLOTS; i++) slot[i].p = NULL;
    int stress_ok = 1;
    for (int it = 0; it < 200000; it++) {
        int i = rnd() % SLOTS;
        uint32_t op = rnd() % 100;
        if (slot[i].p) {
            if (!verify(slot[i].p, slot[i].n, slot[i].pat)) { stress_ok = 0; out("  content mismatch in slot "); dec(i); out("\n"); break; }
            if (op < 45) {                                          /* free */
                kfree(slot[i].p); slot[i].p = NULL;
            } else if (op < 80) {                                   /* realloc */
                uint32_t nn = rnd_size();
                uint8_t *np = krealloc(slot[i].p, nn);
                if (!np) { stress_ok = 0; out("  krealloc returned NULL\n"); break; }
                uint32_t keep = nn < slot[i].n ? nn : slot[i].n;
                if (!verify(np, keep, slot[i].pat)) { stress_ok = 0; out("  realloc lost data\n"); break; }
                slot[i].p = np; slot[i].n = nn; slot[i].pat = (uint8_t)rnd(); fill(np, nn, slot[i].pat);
            }
        } else {
            uint32_t nn = rnd_size();
            uint8_t *np;
            if (op < 60) np = kmalloc(nn);
            else if (op < 80) { np = kcalloc(1, nn); if (np) for (uint32_t k = 0; k < nn; k++) if (np[k]) { stress_ok = 0; out("  kcalloc not zero\n"); } }
            else { uint32_t al = 16u << (rnd() % 9); np = kmemalign(al, nn); if (np && ((uint32_t)np & (al - 1))) { stress_ok = 0; out("  misaligned\n"); } }
            if (np) { slot[i].p = np; slot[i].n = nn; slot[i].pat = (uint8_t)rnd(); fill(np, nn, slot[i].pat); }
        }
        if (!stress_ok) break;
        if (it % 500 == 0) {
            if (heap_check(1) != 0) { stress_ok = 0; out("  heap_check failed during stress\n"); break; }
            if (!all_slots_intact()) { stress_ok = 0; out("  a live block was damaged\n"); break; }
        }
    }
    CHECK(stress_ok, "200000 random alloc/calloc/memalign/realloc/free operations");
    for (int i = 0; i < SLOTS; i++) if (slot[i].p) { if (!verify(slot[i].p, slot[i].n, slot[i].pat)) stress_ok = 0; kfree(slot[i].p); slot[i].p = NULL; }
    CHECK(stress_ok, "all remaining blocks intact before the final free");
    CHECK(heap_used() == 0, "heap_used is 0 after the stress test");
    CHECK(heap_check(1) == 0, "heap consistent after the stress test");
    heap_get_stats(&hs);
    CHECK(hs.free_blocks == hs.regions, "fully coalesced: one free block per region");
    CHECK(hs.errors == 0, "no errors were reported during normal use");
    heap_trim();
    CHECK(pmm_check() == 0, "PMM consistent after the heap stress test");

    /* error detection */
    heap_quiet(1);
    uint32_t e0 = heap_errors();
    uint8_t *x = kmalloc(16);
    kfree(x); kfree(x);
    CHECK(heap_errors() == e0 + 1, "double free detected");
    kfree((void *)0x1234);                       CHECK(heap_errors() == e0 + 2, "free of a wild pointer detected");
    kfree((void *)(RAM_BASE + 0x80000));         CHECK(heap_errors() == e0 + 3, "free of a pointer outside the heap detected");
    uint8_t *y = kmalloc(64);
    kfree(y + 16);                               CHECK(heap_errors() == e0 + 4, "free of an interior pointer detected");
    y[64] = 0x42;                                /* one byte past the end */
    CHECK(heap_check(0) == 1, "heap_check notices the overflow");
    kfree(y);                                    CHECK(heap_errors() == e0 + 5, "buffer overflow noticed at free");
    CHECK(heap_check(0) == 0, "heap healthy again after the overflowing block was freed");
    uint8_t *w = kmalloc(48);
    w[-1] = 0xEE;                                /* underflow: damages this block's own header */
    kfree(w);                                    CHECK(heap_errors() == e0 + 6, "buffer underflow detected");
    heap_quiet(0);
    CHECK(heap_check(0) >= 1, "heap_check flags the damaged header");
}

void _start(void) {
    build_machine();
    test_pmm();
    test_heap();
    out(failures ? "\nRESULT: FAILURES (" : "\nRESULT: ALL PASSED (");
    dec(checks - failures); out("/"); dec(checks); out(" checks)\n");
    sys_exit(failures ? 1 : 0);
}
