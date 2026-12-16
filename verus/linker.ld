/* Verus linker script.
 *
 * The memory manager (pmm.c) uses _kernel_start/_kernel_end to know which RAM the
 * kernel itself occupies, so _kernel_end MUST come after every section (.bss and
 * the stack inside it included).  The old script had a second SECTIONS block that
 * set both symbols to 1 MiB, which made the allocator hand out the kernel's own
 * memory -- that was the "can't type after memtest" bug. */

ENTRY(_start)

SECTIONS
{
    . = 0x100000;               /* 1 MiB: standard Multiboot load address */
    _kernel_start = .;

    .text : {
        KEEP(*(.multiboot))     /* header must be in the first 8 KiB of the image */
        *(.text .text.*)
    }

    .rodata : {
        *(.rodata .rodata.*)
    }

    .data : {
        *(.data .data.*)
    }

    .bss : {
        *(COMMON)
        *(.bss .bss.*)
    }

    . = ALIGN(4096);
    _kernel_end = .;

    /DISCARD/ : {
        *(.comment)
        *(.note .note.*)
        *(.eh_frame .eh_frame.*)
    }
}

ASSERT(_kernel_end > _kernel_start, "_kernel_end must be after _kernel_start")
ASSERT(_kernel_end >= ADDR(.bss) + SIZEOF(.bss), "_kernel_end must be after .bss")
