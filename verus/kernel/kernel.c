#include "rtc.h"
#include "../nema/nema.h"
#include "vga.h"
#include "idt.h"
#include "pic.h"
#include "keyboard.h"
#include "shell.h"
#include "pit.h"
#include "mem.h"
#include "fb.h"
#include "pmm.h"
#include "heap.h"
#include "panic.h"
#include "multiboot.h"
#include "serial.h"

void kmain(uint64_t magic, uint64_t mbi) {
    serial_init();                            /* COM1: boot trace for QEMU */
    serial_print("[verus] kmain entered (long mode)\n");

    stack_guard_init();                    /* canary at the bottom of the stack (checked by the timer) */

    mem_init(magic, mbi);                  /* basic Multiboot memory numbers for the `meminfo` command */
    int pmm_rc = pmm_init(magic, mbi);     /* page allocator: needs the Multiboot memory map */
    serial_print(pmm_rc == PMM_OK ? "[verus] page allocator ready\n"
                                  : "[verus] WARNING: page allocator init failed\n");

    /* Graphics first, so the framebuffer is known before the heap takes any memory.
     * The QEMU/Bochs card is tried first (it supports `res`); real PCs don't have it,
     * so they use the mode GRUB set up. */
    mb2_info_t mb2;
    int parsed = (magic == MB2_MAGIC && mb2_parse(mbi, &mb2) == 0);
    if (fb_init_bga() != 0 && (!parsed || fb_init(&mb2) != 0)) {
        /* A graphics screen we can't draw on: VGA text would be invisible, so stop.
         * Type 2 is VGA text mode, which vga.c handles. */
        if (parsed && mb2.has_fb && mb2.fb_type != 2) {
            serial_print("[verus] ERROR: unsupported framebuffer (need 24/32-bit RGB below 4 GiB). Halting.\n");
            for (;;) __asm__ volatile ("cli; hlt");
        }
    }
    if (fb_active())
        pmm_reserve(fb_base(), fb_bytes());

    int heap_rc = (pmm_rc == PMM_OK) ? heap_init() : -1;
    vga_clear();

    if (pmm_rc != PMM_OK)  vga_print("WARNING: page allocator unavailable (no usable Multiboot memory map)\n");
    else if (heap_rc != 0) vga_print("WARNING: kernel heap could not be created\n");

    idt_init();
    pic_remap();
    keyboard_init();
    pit_init();

    /* Nema: a blank RAM disk is formatted on every boot. */
    rtc_time_t t;
    uint32_t now = 0;
    if (rtc_read(&t) == 0)
        now = nema_stamp(t.year, t.month, t.day, t.hour, t.minute, t.second);
    nema_state_t fs = nema_mount(now);
    serial_print(fs == NEMA_DAMAGED ? "[nema] ERROR: damaged, not mounted\n"
                                    : "[nema] mounted\n");

    shell_init();

    serial_print("[verus] boot sequence complete, entering shell loop\n");


    /* The keyboard interrupt only queues keys; the shell runs here, in normal context. */
    for (;;) {
        __asm__ volatile ("cli");
        if (keyboard_empty()) {
            __asm__ volatile ("sti; hlt");           /* sti;hlt is atomic: no key can slip in between */
            continue;
        }
        __asm__ volatile ("sti");

        int ev;
        while ((ev = keyboard_pop()) != -1) {
            if (ev == KEY_UP)        shell_history_up();
            else if (ev == KEY_DOWN) shell_history_down();
            else                     shell_input((char)ev);
        }
    }
}
