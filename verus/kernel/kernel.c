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

void kmain(unsigned int magic, unsigned int mbi) {
    stack_guard_init();                    /* canary at the bottom of the stack (checked by the timer) */

    mem_init(magic, mbi);                  /* basic Multiboot memory numbers for the `meminfo` command */
    int pmm_rc = pmm_init(magic, mbi);     /* page allocator: needs the Multiboot memory map */

    /* Graphics first, so the framebuffer is known before the heap takes any memory:
     * use the mode GRUB set up if there is one, otherwise program the QEMU/Bochs card. */
    if (magic != MULTIBOOT_BOOTLOADER_MAGIC || fb_init((mb_info_t *)mbi) != 0)
        fb_init_bga();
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

    shell_init();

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
