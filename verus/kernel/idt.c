#include "idt.h"
#include "vga.h"
#include <stdint.h>

/* 64-bit IDT gate: 16 bytes.
 *   offset_low  u16 | selector u16 | ist u8 | flags u8
 *   offset_mid  u16 | offset_high u32 | reserved u32 */
struct idt_entry {
    uint16_t offset_low;
    uint16_t selector;
    uint8_t  ist;
    uint8_t  flags;       /* 0x8E = present, 64-bit gate, DPL0 */
    uint16_t offset_mid;
    uint32_t offset_high;
    uint32_t reserved;
} __attribute__((packed));

/* LIDT operand: 16-bit limit, then 64-bit base. */
struct idt_ptr {
    uint16_t limit;
    uint64_t base;
} __attribute__((packed));

/* Stack frame passed to exception_handler (see isr_common in boot.s),
 * low -> high: 15 GPRs, vector, error code, rip, cs, rflags, rsp, ss. */
struct regs {
    uint64_t r15, r14, r13, r12, r11, r10, r9, r8;
    uint64_t rdi, rsi, rbp, rdx, rcx, rbx, rax;
    uint64_t vector, err_code;
    uint64_t rip, cs, rflags, rsp, ss;
};

#define IDT_ENTRIES 256
struct idt_entry idt[IDT_ENTRIES];
struct idt_ptr idtp;

static const char *exception_names[] = {
    "Divide by zero",
    "Debug",
    "Non-maskable interrupt",
    "Breakpoint",
    "Overflow",
    "Bound range exceeded",
    "Invalid opcode",
    "Device not available",
    "Double fault",
    "Coprocessor segment overrun",
    "Invalid TSS",
    "Segment not present",
    "Stack-segment fault",
    "General protection fault",
    "Page fault",
    "Reserved",
    "x87 floating-point error",
    "Alignment check",
    "Machine check",
    "SIMD floating-point error",
    "Virtualization exception",
    "Control protection exception",
    "Reserved", "Reserved", "Reserved", "Reserved", "Reserved", "Reserved",
    "Hypervisor injection",
    "VMM communication",
    "Security exception",
    "Reserved"
};

_Static_assert(sizeof(exception_names) / sizeof(exception_names[0]) == 32,
               "exception_names must have exactly 32 entries");

static void print_hex64(uint64_t v) {
    const char *digits = "0123456789ABCDEF";
    vga_print("0x");
    for (int i = 15; i >= 0; i -= 4) {
        vga_putchar(digits[(v >> i) & 0xF]);
    }
}

void exception_handler(struct regs *r) {
    vga_set_color(0x4F);   /* white on red */
    vga_print("\n*** CPU EXCEPTION: ");
    vga_print(r->vector < 32 ? exception_names[r->vector] : "Unknown");
    vga_print(" ***\n\n");

    vga_print("Vector: ");     print_hex64(r->vector);
    vga_print("  Error code: "); print_hex64(r->err_code);
    vga_print("\nRIP:    ");    print_hex64(r->rip);
    vga_print("\nCS: ");        print_hex64(r->cs);
    vga_print("  RFLAGS: ");    print_hex64(r->rflags);
    vga_print("\nRSP:    ");    print_hex64(r->rsp);
    vga_print("  SS: ");        print_hex64(r->ss);

    if (r->vector == 14) {
        uint64_t cr2;
        __asm__ volatile ("mov %%cr2, %0" : "=r"(cr2));
        vga_print("\nFaulting address (CR2): ");
        print_hex64(cr2);
    }

    vga_print("\n\nSystem halted.\n");
    for (;;) {
        __asm__ volatile ("cli; hlt");
    }
}

static void idt_set_gate(int num, uint64_t base, uint16_t sel, uint8_t flags) {
    idt[num].offset_low  = (uint16_t)(base & 0xFFFF);
    idt[num].offset_mid  = (uint16_t)((base >> 16) & 0xFFFF);
    idt[num].offset_high = (uint32_t)((base >> 32) & 0xFFFFFFFFu);
    idt[num].selector = sel;
    idt[num].ist = 0;
    idt[num].flags = flags;
    idt[num].reserved = 0;
}

extern void idt_load(uintptr_t);
extern uint64_t isr_stub_table[];
extern void irq0_handler(void);
extern void irq1_handler(void);

void idt_init(void) {
    idtp.limit = (sizeof(struct idt_entry) * IDT_ENTRIES) - 1;
    idtp.base = (uint64_t)(uintptr_t)&idt;

    for (int i = 0; i < IDT_ENTRIES; i++) {
        idt_set_gate(i, 0, 0, 0);
    }

    /* CPU exceptions: vectors 0-31 */
    for (int i = 0; i < 32; i++) {
        idt_set_gate(i, isr_stub_table[i], 0x08, 0x8E);
    }

    /* Hardware interrupts */
    idt_set_gate(32, (uint64_t)(uintptr_t)irq0_handler, 0x08, 0x8E);  /* timer */
    idt_set_gate(33, (uint64_t)(uintptr_t)irq1_handler, 0x08, 0x8E);  /* keyboard */

    idt_load((uintptr_t)&idtp);
}