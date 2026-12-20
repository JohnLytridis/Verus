/* serial.c - minimal 16550-style serial port driver (COM1).
 *
 * Used for early-boot diagnostics (the framebuffer and interrupts are not
 * up yet) and for headless testing under QEMU (-serial stdio). */

#include "io.h"
#include "serial.h"

#define LSR 5          /* line status register */
#define THRE 0x20      /* transmitter holding register empty */
#define DATA_READY 0x01

void serial_init(void)
{
    outb(COM1 + 1, 0x00);  /* disable interrupts               */
    outb(COM1 + 3, 0x80);  /* DLAB on: set baud rate divisor   */
    outb(COM1 + 0, 0x01);  /* divisor 1 -> 115200 baud @ 1.8432 MHz */
    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x03);  /* DLAB off, 8N1                    */
    outb(COM1 + 2, 0xC7);  /* enable + clear FIFO, trigger level 14 */
    outb(COM1 + 4, 0x0B);  /* DTR | RTS | OUT2 (IRQ enable)    */
}

void serial_putc(char c)
{
    while ((inb(COM1 + LSR) & THRE) == 0)
        ;
    outb(COM1, (unsigned char)c);
}

void serial_print(const char *s)
{
    while (*s) {
        if (*s == '\n')
            serial_putc('\r');
        serial_putc(*s++);
    }
}