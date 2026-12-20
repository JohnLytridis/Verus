/* kernel.c -- Milestone 1: prove the long-mode switch.
 *
 * COM1 output only: no framebuffer, interrupts, or heap yet (the full boot
 * sequence returns in the next step).  This also hexdumps the whole
 * Multiboot2 information structure GRUB handed over, so the next step can
 * write the memory-map parser against real data instead of a spec page. */

#include "serial.h"
#include <stdint.h>

static const char hexd[] = "0123456789abcdef";

static void print_hex64(uint64_t v)
{
    for (int i = 15; i >= 0; i--)
        serial_putc(hexd[(v >> (i * 4)) & 0xF]);
}

static void print_hex32(uint32_t v)
{
    for (int i = 7; i >= 0; i--)
        serial_putc(hexd[(v >> (i * 4)) & 0xF]);
}

static void print_dec(uint32_t v)
{
    char buf[12];
    int i = 11;
    buf[i] = '\0';
    if (v == 0) {
        serial_print("0");
        return;
    }
    while (v != 0 && i > 0) {
        buf[--i] = (char)('0' + (v % 10));
        v /= 10;
    }
    serial_print(&buf[i]);
}

static void hexdump(uintptr_t p, uint32_t off, uint32_t n)
{
    const uint8_t *b = (const uint8_t *)p;
    for (uint32_t i = 0; i < n; i += 16) {
        serial_print("[mbi] ");
        print_hex32(off + i);
        serial_print(": ");
        for (uint32_t j = 0; j < 16; j++) {
            if (i + j < n) {
                uint8_t c = b[i + j];
                serial_putc(hexd[c >> 4]);
                serial_putc(hexd[c & 0xF]);
                serial_putc(' ');
            } else {
                serial_print("   ");
            }
        }
        serial_print(" |");
        for (uint32_t j = 0; j < 16 && i + j < n; j++) {
            uint8_t c = b[i + j];
            serial_putc((c >= 0x20 && c < 0x7F) ? (char)c : '.');
        }
        serial_print("|\n");
    }
}

void kmain(unsigned long mbi)
{
    serial_init();
    serial_print("\n[verus] 64-bit kernel entry OK (long mode active)\n");

    serial_print("[verus] mbi = 0x");
    print_hex64((uint64_t)mbi);
    serial_print("\n");

    if (mbi == 0) {
        serial_print("[verus] no Multiboot2 info structure\n");
        for (;;)
            __asm__ volatile ("cli; hlt");
    }

    volatile uint32_t *mb2 = (volatile uint32_t *)mbi;
    uint32_t total = mb2[0];
    serial_print("[verus] MB2 total_size = ");
    print_dec(total);
    serial_print("\n");

    hexdump(mbi, 0, total > 1024 ? 1024 : total);

    for (;;)
        __asm__ volatile ("cli; hlt");
}