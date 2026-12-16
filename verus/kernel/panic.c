#include "panic.h"
#include "vga.h"
#include <stdint.h>

#define STACK_CANARY 0x57AC4C4Bu           /* arbitrary pattern */
#define GUARD_WORDS  4

extern uint32_t stack_bottom[];            /* boot.s */

void kpanic(const char *msg) {
    __asm__ volatile ("cli");
    vga_set_color(0x4F);                   /* white on red */
    vga_print("\n*** KERNEL PANIC: ");
    vga_print(msg);
    vga_print(" ***\nSystem halted.\n");
    for (;;) __asm__ volatile ("cli; hlt");
}

void stack_guard_init(void) {
    for (int i = 0; i < GUARD_WORDS; i++) stack_bottom[i] = STACK_CANARY;
}

void stack_guard_check(void) {
    for (int i = 0; i < GUARD_WORDS; i++)
        if (stack_bottom[i] != STACK_CANARY) kpanic("kernel stack overflow");
}
