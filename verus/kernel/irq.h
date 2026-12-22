/* irq.h - save/restore the interrupt flag around short critical sections.
 *
 * irq_save() returns the previous EFLAGS and disables interrupts; irq_restore()
 * re-enables them only if they were enabled before, so the calls nest safely. */
#ifndef IRQ_H
#define IRQ_H

#include <stdint.h>

#ifdef VERUS_HOST_TEST                 /* unit tests run as an ordinary user program */
static inline uint32_t irq_save(void) { return 0; }
static inline void irq_restore(uint32_t flags) { (void)flags; }
#else
static inline uint32_t irq_save(void) {
    uint64_t flags;
    __asm__ volatile ("pushfq; popq %0; cli" : "=r"(flags) : : "memory");
    return (uint32_t)flags;
}
static inline void irq_restore(uint32_t flags) {
    if (flags & 0x200u) __asm__ volatile ("sti" : : : "memory");
}
#endif

#endif
