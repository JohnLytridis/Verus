/* pmm.h - physical memory manager (page allocator)
 *
 * Tracks every 4 KiB page of the first 4 GiB with two bitmaps:
 *   used  : 1 = not available for allocation (allocated OR reserved)
 *   rsvd  : 1 = permanently reserved (BIOS area, kernel image, boot info,
 *               framebuffer, firmware-reserved ranges, holes in the memory map)
 * pmm_free() refuses reserved pages, misaligned addresses and double frees.
 * All public functions are safe to call with interrupts enabled. */
#ifndef PMM_H
#define PMM_H

#include <stdint.h>
#include <stddef.h>

#define PAGE_SIZE   4096u
#define PAGE_SHIFT  12

/* pmm_init() results */
#define PMM_OK            0
#define PMM_ERR_MAGIC    -1     /* not booted by a Multiboot loader            */
#define PMM_ERR_NOMAP    -2     /* loader gave us no memory information        */
#define PMM_ERR_KERNEL   -3     /* linker symbols don't cover the kernel image */

typedef struct {
    uint32_t ram_pages;         /* pages the firmware reports as usable RAM      */
    uint32_t managed_pages;     /* usable RAM minus pages we reserved            */
    uint32_t free_pages;
    uint32_t used_pages;        /* managed_pages - free_pages (i.e. allocated)   */
    uint32_t reserved_pages;    /* usable RAM we keep for ourselves (kernel, ...) */
    uint32_t highest_page;      /* one past the highest usable page              */
    uint32_t alloc_calls, free_calls, failed_allocs, bad_frees;
} pmm_stats_t;

int      pmm_init(uint64_t magic, uint64_t mbi_addr);
int      pmm_ready(void);

void    *pmm_alloc(void);                         /* one page, or NULL            */
void    *pmm_alloc_zeroed(void);                  /* one zero-filled page         */
void    *pmm_alloc_contiguous(size_t pages);      /* n adjacent pages, or NULL    */
/* n adjacent pages whose first page is a multiple of align_pages (power of 2)
 * and which lie entirely inside [min_addr, max_addr).  Use max_addr = 0 for
 * "no upper limit".  This is what DMA buffers need (e.g. below 16 MiB). */
void    *pmm_alloc_range(size_t pages, size_t align_pages, uint32_t min_addr, uint32_t max_addr);
#define  PMM_DMA_LIMIT 0x01000000u                /* 16 MiB: ISA DMA reach        */

int      pmm_free(void *page);                    /* 0 ok, -1 rejected            */
int      pmm_free_contiguous(void *first, size_t pages);

/* Mark [base, base+len) as reserved (framebuffer, MMIO, ...).  Free pages in the
 * range are withdrawn; allocated pages are left alone but can no longer be freed. */
void     pmm_reserve(uint64_t base, uint64_t len);

uint32_t pmm_free_pages(void);
uint32_t pmm_total_pages(void);                   /* one past highest usable page */
void     pmm_get_stats(pmm_stats_t *out);
int      pmm_is_free(uint32_t addr);
int      pmm_is_reserved(uint32_t addr);

/* Self-check: recount both bitmaps and compare with the counters.  Returns the
 * number of inconsistencies found (0 = healthy). */
int      pmm_check(void);

/* Copy of the firmware memory map, for the `memmap` command. */
int      pmm_fw_region_count(void);
int      pmm_fw_region(int i, uint64_t *base, uint64_t *len, uint32_t *type);
void     pmm_kernel_range(uint64_t *start, uint64_t *end);

#endif
