#include "pic.h"
#include "io.h"

static inline void io_wait(void) { outb(0x80, 0); }   /* ~1 us on any PC */

#define PIC1 0x20
#define PIC2 0xA0
#define PIC1_COMMAND PIC1
#define PIC1_DATA (PIC1+1)
#define PIC2_COMMAND PIC2
#define PIC2_DATA (PIC2+1)

void pic_remap(void) {
    outb(PIC1_COMMAND, 0x11); io_wait();
    outb(PIC2_COMMAND, 0x11); io_wait();

    outb(PIC1_DATA, 0x20); io_wait();  // IRQ0-7 -> interrupts 32-39
    outb(PIC2_DATA, 0x28); io_wait();  // IRQ8-15 -> interrupts 40-47

    outb(PIC1_DATA, 0x04); io_wait();
    outb(PIC2_DATA, 0x02); io_wait();

    outb(PIC1_DATA, 0x01); io_wait();
    outb(PIC2_DATA, 0x01); io_wait();

    outb(PIC1_DATA, 0xFC); io_wait();  // IRQ0 (timer) and IRQ1 (keyboard) enabled
    outb(PIC2_DATA, 0xFF); io_wait();  // everything on the second PIC masked
}