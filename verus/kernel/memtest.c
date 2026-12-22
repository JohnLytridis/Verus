/* memtest.c - shell commands for inspecting and testing the memory manager:
 *   mem        summary of physical memory and the heap
 *   memmap     the firmware memory map and where the kernel lives
 *   memtest    self-test of the page allocator and heap (about 60 checks + a stress run)
 *   heapcheck  verify every heap block and both page bitmaps
 *   leaks      list live heap allocations with their callers
 *
 * Everything prints through vga_print(); to redirect the output change OUT below. */
#include "pmm.h"
#include "heap.h"
#include "kstring.h"
#include "vga.h"
#include <stdint.h>
#include <stddef.h>

#define OUT(s) vga_print(s)

/* ---- printing helpers --------------------------------------------------- */
static void print_uint(uint32_t v) {
    char buf[11]; int i = 10; buf[i] = 0;
    if (v == 0) buf[--i] = '0';
    while (v) { buf[--i] = (char)('0' + v % 10); v /= 10; }
    OUT(&buf[i]);
}

static void print_hex32(uint32_t v) {
    const char *d = "0123456789ABCDEF";
    char buf[11]; buf[0] = '0'; buf[1] = 'x'; buf[10] = 0;
    for (int i = 0; i < 8; i++) buf[2 + i] = d[(v >> (28 - 4 * i)) & 0xF];
    OUT(buf);
}

static void print_hex64(uint64_t v) {            /* 8 digits below 4 GiB, 16 above */
    if (v >> 32) { print_hex32((uint32_t)(v >> 32)); OUT("'"); }
    print_hex32((uint32_t)v);
}

static void print_kib(uint32_t bytes) { print_uint(bytes / 1024); OUT(" KiB"); }

/* ---- commands ----------------------------------------------------------- */
void cmd_mem(void) {
    pmm_stats_t p; pmm_get_stats(&p);
    heap_stats_t h; heap_get_stats(&h);
    uint64_t ks, ke; pmm_kernel_range(&ks, &ke);

    OUT("Physical memory (4 KiB pages)\n");
    OUT("  usable RAM : "); print_kib(p.ram_pages * PAGE_SIZE);   OUT("\n");
    OUT("  free       : "); print_kib(p.free_pages * PAGE_SIZE);  OUT("\n");
    OUT("  allocated  : "); print_kib(p.used_pages * PAGE_SIZE);  OUT("\n");
    OUT("  reserved   : "); print_kib(p.reserved_pages * PAGE_SIZE); OUT("  (BIOS area, kernel, boot info, firmware)\n");
    OUT("  kernel     : "); print_hex32(ks); OUT(" - "); print_hex32(ke); OUT("  ("); print_kib(ke - ks); OUT(")\n");
    OUT("Kernel heap\n");
    OUT("  size       : "); print_kib((uint32_t)h.total); OUT(" in "); print_uint(h.regions); OUT(" region(s)\n");
    OUT("  used       : "); print_kib((uint32_t)h.used); OUT(" in "); print_uint(h.used_blocks);
    OUT(" block(s), peak "); print_kib((uint32_t)h.peak_used); OUT("\n");
    OUT("  free       : "); print_kib((uint32_t)h.free); OUT(" in "); print_uint(h.free_blocks);
    OUT(" block(s), largest "); print_kib((uint32_t)h.largest_free); OUT("\n");
    OUT("  calls      : "); print_uint(h.allocs); OUT(" alloc, "); print_uint(h.frees); OUT(" free, ");
    print_uint(h.errors); OUT(" error(s)\n");
}

void cmd_memmap(void) {
    static const char *names[] = { "?", "usable", "reserved", "ACPI reclaimable", "ACPI NVS", "bad RAM" };
    OUT("Firmware memory map:\n");
    for (int i = 0; i < pmm_fw_region_count(); i++) {
        uint64_t base, len; uint32_t type;
        pmm_fw_region(i, &base, &len, &type);
        OUT("  "); print_hex64(base); OUT(" - "); print_hex64(base + len - 1);
        OUT("  "); OUT(type < 6 ? names[type] : names[0]); OUT("\n");
    }
    if (pmm_fw_region_count() == 0) OUT("  (none reported by the boot loader)\n");
}

void cmd_heapcheck(void) {
    int h = heap_check(1);
    int p = pmm_check();
    OUT(h == 0 ? "heap: OK\n" : "heap: PROBLEMS FOUND (see above)\n");
    OUT(p == 0 ? "page allocator: OK\n" : "page allocator: INCONSISTENT\n");
}

void cmd_leaks(void) { heap_dump_leaks(20); }

/* ---- self-test ---------------------------------------------------------- */
static int failures;
#define CHECK(cond, name) do {                                  \
    if (cond) { OUT("  ok   "); }                               \
    else      { OUT("  FAIL "); failures++; }                   \
    OUT(name); OUT("\n");                                       \
} while (0)

#define TEST_PAGES 1024
#define SLOTS 64
static uint32_t test_pages[TEST_PAGES];
static struct { uint8_t *p; uint32_t n; uint8_t pat; } slot[SLOTS];

static uint32_t rng = 0x2545F491u;
static uint32_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }
static void fill(uint8_t *p, uint32_t n, uint8_t pat) { for (uint32_t i = 0; i < n; i++) p[i] = (uint8_t)(pat + i); }
static int  verify(const uint8_t *p, uint32_t n, uint8_t pat) { for (uint32_t i = 0; i < n; i++) if (p[i] != (uint8_t)(pat + i)) return 0; return 1; }

static void test_pmm(void) {
    OUT("Page allocator\n");
    uint64_t ks, ke; pmm_kernel_range(&ks, &ke);
    uint32_t free0 = pmm_free_pages();
    CHECK(pmm_check() == 0, "bitmaps consistent");

    int good = 1, n = 0;
    for (; n < TEST_PAGES; n++) {
        uint32_t a = (uint32_t)(uintptr_t)pmm_alloc();
        if (!a) break;
        test_pages[n] = a;
        if ((a & (PAGE_SIZE - 1)) || a < 0x100000u || (a >= ks && a < ke) || pmm_is_reserved(a) || pmm_is_free(a)) good = 0;
        for (int j = 0; j < n; j++) if (test_pages[j] == a) good = 0;
    }
    CHECK(n == TEST_PAGES, "allocated 1024 pages");
    CHECK(good, "pages are aligned, above 1 MiB, outside the kernel, unique");
    CHECK(pmm_free_pages() == free0 - TEST_PAGES, "free count dropped by 1024");
    int intact = 1;
    for (int i = 0; i < n; i++) { uint32_t *p = (uint32_t *)(uintptr_t)test_pages[i]; for (int k = 0; k < 1024; k++) p[k] = test_pages[i] ^ (uint32_t)k; }
    for (int i = 0; i < n; i++) { uint32_t *p = (uint32_t *)(uintptr_t)test_pages[i]; for (int k = 0; k < 1024; k++) if (p[k] != (test_pages[i] ^ (uint32_t)k)) intact = 0; }
    CHECK(intact, "every page holds its own data");
    for (int i = 0; i < n; i++) pmm_free((void *)(uintptr_t)test_pages[i]);
    CHECK(pmm_free_pages() == free0, "all pages freed, count restored");
    CHECK(((uint32_t *)(uintptr_t)test_pages[0])[5] == 0xDDDDDDDDu, "freed pages are poisoned with 0xDD");
    CHECK(pmm_check() == 0, "bitmaps consistent after freeing");

    CHECK(pmm_free((void *)ks) == -1, "kernel page cannot be freed");
    CHECK(pmm_free((void *)0x0) == -1, "page 0 cannot be freed");
    CHECK(pmm_free((void *)0x1234) == -1, "misaligned address rejected");
    void *pg = pmm_alloc();
    CHECK(pmm_free(pg) == 0 && pmm_free(pg) == -1, "double free rejected");
    CHECK(pmm_free_pages() == free0, "bad frees did not change the count");

    void *run = pmm_alloc_contiguous(16);
    CHECK(run != NULL, "16 contiguous pages");
    CHECK(pmm_free_contiguous(run, 16) == 0, "run freed");
    void *al = pmm_alloc_range(4, 64, 0, 0);
    CHECK(al && ((uint32_t)(uintptr_t)al & (64 * PAGE_SIZE - 1)) == 0, "run aligned to 256 KiB");
    pmm_free_contiguous(al, 4);
    void *dma = pmm_alloc_range(4, 1, 0, PMM_DMA_LIMIT);
    CHECK(dma && (uint32_t)(uintptr_t)dma + 4 * PAGE_SIZE <= PMM_DMA_LIMIT, "DMA buffer below 16 MiB");
    if (dma) pmm_free_contiguous(dma, 4);
    uint32_t *z = pmm_alloc_zeroed();
    int zero = z != NULL; for (int i = 0; z && i < 1024; i++) if (z[i]) zero = 0;
    CHECK(zero, "pmm_alloc_zeroed returns a zero page");
    if (z) pmm_free(z);
    CHECK(pmm_free_pages() == free0, "free count restored");
}

static void test_heap(void) {
    OUT("Heap\n");
    size_t used0 = heap_used();
    CHECK(heap_check(0) == 0, "heap consistent before the test");
    CHECK(kmalloc(0) == NULL, "kmalloc(0) is NULL");
    CHECK(kmalloc(0x7FFFFFFF) == NULL, "absurd request refused");
    CHECK(kcalloc(0x10000, 0x10000) == NULL, "kcalloc overflow refused");

    uint8_t *a = kmalloc(100), *b = kmalloc(5000), *c = kmalloc(32);
    CHECK(a && b && c, "three allocations succeed");
    CHECK((((uint32_t)(uintptr_t)a | (uint32_t)(uintptr_t)b | (uint32_t)(uintptr_t)c) & 15) == 0, "16-byte aligned");
    fill(a, 100, 1); fill(b, 5000, 2); fill(c, 32, 3);
    CHECK(verify(a, 100, 1) && verify(b, 5000, 2) && verify(c, 32, 3), "blocks do not overlap");
    kfree(b);
    uint8_t *d = kmalloc(200);
    CHECK(d == b, "freed hole is reused");
    kfree(d); kfree(a); kfree(c);
    CHECK(heap_used() == used0, "heap_used back to its starting value");
    CHECK(heap_check(0) == 0, "heap consistent after basic use");

    heap_stats_t hs; heap_get_stats(&hs);
    uint8_t *big = kmalloc(hs.largest_free);
    CHECK(big != NULL, "the largest free block can be allocated in one piece");
    kfree(big);

    uint8_t *z = kcalloc(64, 4);
    int zero = z != NULL; for (int i = 0; z && i < 256; i++) if (z[i]) zero = 0;
    CHECK(zero, "kcalloc zeroes memory");
    if (z) { fill(z, 256, 7); z = krealloc(z, 4096); }
    CHECK(z && verify(z, 256, 7), "krealloc grow keeps the data");
    if (z) z = krealloc(z, 32);
    CHECK(z && verify(z, 32, 7), "krealloc shrink keeps the data");
    kfree(z);

    int al_ok = 1;
    for (uint32_t al = 32; al <= 65536; al <<= 1) {
        uint8_t *p = kmemalign(al, 100);
        if (!p || ((uint32_t)(uintptr_t)p & (al - 1))) al_ok = 0;
        kfree(p);
    }
    CHECK(al_ok, "kmemalign 32 .. 64 KiB");

    uint32_t pages_before = pmm_free_pages();
    uint8_t *huge = kmalloc(3u << 20);
    CHECK(huge != NULL, "3 MiB request makes the heap grow");
    if (huge) { memset(huge, 0x5A, 3u << 20); kfree(huge); }
    size_t rel = heap_trim();
    CHECK(rel >= (3u << 20) || huge == NULL, "heap_trim returns the extra region to the page allocator");
    CHECK(pmm_free_pages() == pages_before || huge == NULL, "page allocator got the pages back");
    CHECK(heap_check(0) == 0 && pmm_check() == 0, "heap and page allocator consistent after growth and trim");

    /* error detection, with the warnings silenced */
    heap_quiet(1);
    uint32_t e0 = heap_errors();
    uint8_t *x = kmalloc(16);
    kfree(x); kfree(x);
    CHECK(heap_errors() == e0 + 1, "double free detected");
    kfree((void *)0x1234);
    CHECK(heap_errors() == e0 + 2, "wild pointer detected");
    uint8_t *y = kmalloc(64);
    y[64] = 0x42;                                       /* one byte past the end */
    CHECK(heap_check(0) == 1, "heap_check notices the overflow");
    kfree(y);
    CHECK(heap_errors() == e0 + 3, "overflow reported when the block is freed");
    heap_quiet(0);
    CHECK(heap_check(0) == 0, "heap healthy afterwards");

    /* stress: random allocate / reallocate / free with content verification */
    int ok = 1;
    for (int i = 0; i < SLOTS; i++) slot[i].p = NULL;
    for (int it = 0; it < 20000 && ok; it++) {
        int i = (int)(rnd() % SLOTS);
        uint32_t op = rnd() % 100;
        uint32_t r = rnd() % 100;
        uint32_t n = r < 70 ? 1 + rnd() % 100 : (r < 97 ? 1 + rnd() % 3000 : 1 + rnd() % 40000);
        if (slot[i].p) {
            if (!verify(slot[i].p, slot[i].n, slot[i].pat)) { ok = 0; break; }
            if (op < 50) { kfree(slot[i].p); slot[i].p = NULL; }
            else if (op < 80) {
                uint8_t *np = krealloc(slot[i].p, n);
                if (!np) { ok = 0; break; }
                uint32_t keep = n < slot[i].n ? n : slot[i].n;
                if (!verify(np, keep, slot[i].pat)) { ok = 0; break; }
                slot[i].p = np; slot[i].n = n; slot[i].pat = (uint8_t)rnd(); fill(np, n, slot[i].pat);
            }
        } else {
            uint8_t *np = (op < 80) ? kmalloc(n) : kmemalign(16u << (rnd() % 6), n);
            if (np) { slot[i].p = np; slot[i].n = n; slot[i].pat = (uint8_t)rnd(); fill(np, n, slot[i].pat); }
        }
        if (it % 1000 == 0 && heap_check(0) != 0) ok = 0;
    }
    for (int i = 0; i < SLOTS; i++) if (slot[i].p) { if (!verify(slot[i].p, slot[i].n, slot[i].pat)) ok = 0; kfree(slot[i].p); }
    CHECK(ok, "20000 random alloc/realloc/free operations, data intact");
    CHECK(heap_used() == used0, "heap_used back to its starting value after the stress run");
    CHECK(heap_check(0) == 0 && pmm_check() == 0, "heap and page allocator consistent after the stress run");
    heap_trim();
}

void cmd_memtest(void) {
    failures = 0;
    if (!pmm_ready()) { OUT("page allocator is not running, nothing to test\n"); return; }
    test_pmm();
    test_heap();
    OUT(failures ? "RESULT: FAILURES\n" : "RESULT: ALL PASSED\n");
}
