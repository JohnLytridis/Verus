/* heap.h - kernel heap: kmalloc / kfree and friends
 *
 *  - grows on demand by taking contiguous page runs from the physical memory
 *    manager (and heap_trim() can give completely free runs back)
 *  - first-fit with block splitting and immediate coalescing
 *  - every block has a checksummed header and a tail canary, so double frees,
 *    frees of wild pointers and buffer overflows are detected and reported
 *  - kmalloc'd memory is pre-filled with 0xCD and freed memory with 0xDD, which
 *    makes use of uninitialised or freed memory easy to spot in a dump
 *  - every allocation remembers its caller, see heap_dump_leaks()
 * All functions are safe to call with interrupts enabled. */
#ifndef HEAP_H
#define HEAP_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    size_t   total;          /* bytes managed by the heap (all regions)            */
    size_t   used;           /* bytes in allocated blocks, headers included        */
    size_t   free;           /* total - used                                       */
    size_t   largest_free;   /* biggest single payload kmalloc could satisfy now   */
    size_t   peak_used;
    uint32_t used_blocks, free_blocks, regions;
    uint32_t allocs, frees, errors;
} heap_stats_t;

int    heap_init(void);                       /* 0 ok, -1 no memory                 */

void  *kmalloc(size_t n);                     /* NULL on failure or n == 0          */
void  *kcalloc(size_t count, size_t size);    /* zero-filled, overflow-checked      */
void  *krealloc(void *p, size_t n);           /* grows/shrinks in place when it can */
void  *kmemalign(size_t align, size_t n);     /* align: power of two, up to 1 MiB   */
void   kfree(void *p);                        /* kfree(NULL) is fine                */

size_t heap_used(void);
size_t heap_total(void);
void   heap_get_stats(heap_stats_t *out);

/* Walk every block and verify headers, links, canaries and the byte counts.
 * Returns the number of problems found (0 = healthy); verbose prints each one. */
int    heap_check(int verbose);

/* Give completely unused regions back to the physical memory manager.
 * Returns the number of bytes released. */
size_t heap_trim(void);

/* Print up to `max` live allocations (address, size, sequence number, caller). */
void   heap_dump_leaks(int max);

uint32_t heap_errors(void);                   /* bad frees + overflows seen so far  */
void     heap_quiet(int on);                  /* 1 = don't print error messages     */

#endif
