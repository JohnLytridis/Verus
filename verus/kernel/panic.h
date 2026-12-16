#ifndef PANIC_H
#define PANIC_H

/* Print a red message and halt the CPU for good. */
void kpanic(const char *msg) __attribute__((noreturn));

/* Kernel stack guard: a few canary words sit at the very bottom of the stack
 * (boot.s).  If something overflows the stack they change, and the timer
 * interrupt calls stack_guard_check() to notice and panic. */
void stack_guard_init(void);
void stack_guard_check(void);

#endif
