/* Verus linker script -- 64-bit kernel.
 *
 * The kernel is a Multiboot2 ELF executable (x86-64) loaded at 1 MiB.  The MB2
 * header lives in the first bytes of .text so GRUB finds its magic inside the
 * first 8 KiB of the file.
 *
 * The memory manager (pmm.c) uses _kernel_start/_kernel_end to know which RAM the
 * kernel itself occupies, so _kernel_end MUST come after every section (.bss and
 * the stack inside it included).  boot.s zeroes [__bss_start, __bss_end) before
 * it builds page tables, so that range must cover every .bss object too. */

ENTRY(_start)
OUTPUT_FORMAT(elf64-x86-64)

SECTIONS
{
    . = 0x100000;               /* 1 MiB: standard Multiboot load address */
    _kernel_start = .;

    .text : {
        KEEP(*(.multiboot))     /* MB2 header must be in the first 8 KiB of the image */
        *(.text .text.*)
    }

    .rodata : {
        *(.rodata .rodata.*)
    }

    .data : {
        *(.data .data.*)
    }

    .bss : {
        __bss_start = .;        /* boot.s zeroes up to __bss_end */
        *(COMMON)
        *(.bss .bss.*)
        __bss_end = .;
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