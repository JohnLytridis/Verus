# boot.s - Multiboot2 64-bit entry point
#
# GRUB enters the kernel here in 32-bit protected mode:
#   EAX = 0x36D76289   (Multiboot2 magic)
#   EBX = physical address of the Multiboot2 information structure
# The kernel performs the entire switch to long mode itself:
#   zero .bss, build identity page tables (first 4 GiB, 2 MiB pages),
#   enable PAE, load CR3, set EFER.LME, load a 64-bit GDT, enable
#   paging, then far jump into 64-bit mode.

.set MB2_MAGIC,  0xE85250D6
.set MB2_ARCH,   0                    # i386 (protected-mode) entry

# ---------- Multiboot2 header ----------
# Must live in the first 8 KiB of the image and be 8-byte aligned;
# the linker places .multiboot first in .text.
.section .multiboot
.align 8
mb2_header:
    .long MB2_MAGIC
    .long MB2_ARCH
    .long mb2_header_end - mb2_header
    .long -(MB2_MAGIC + MB2_ARCH + (mb2_header_end - mb2_header))
    # Framebuffer request tag: ask GRUB for a graphics mode.
    .align 8
    .short 5                          # type: framebuffer
    .short 1                          # flags: optional (boot even if unavailable)
    .long 20                          # size of this tag
    .long 0                           # width  (0 = no preference)
    .long 0                           # height (0 = no preference)
    .long 32                          # bits per pixel
    .align 8
    .long 0                           # end tag: type
    .long 8                           # end tag: size
mb2_header_end:

# ---------- .bss: page tables, kernel stack, saved MBI pointer ----------
.section .bss
.align 4096
pml4:
    .skip 4096
pdpt:
    .skip 4096
pd:
    .skip 4 * 4096                    # 4 page directories -> 4 GiB

.align 16
.global stack_bottom
.global stack_top
stack_bottom:
    .skip 65536                       # 64 KiB kernel stack (see panic.c stack guard)
stack_top:

mbi_save:
    .skip 4                           # physical address of the MB2 info structure
magic_save:
    .skip 4                           # Multiboot2 magic from EAX at kernel entry

# ---------- 32-bit entry: build long mode ----------
.section .text
.code32
.global _start
.type _start, @function
_start:
    cli
    cld
    movl %eax, %esi                   # EAX = Multiboot2 magic; stash it (rep stosb
                                      # clobbers EAX, and .bss is not writable yet)

    # Kernel stack lives in .bss, 16-byte aligned.
    movl $stack_top, %esp

    # Zero .bss: page tables, stack and all C statics live there, and GRUB
    # does not guarantee a zeroed .bss for a Multiboot2 ELF.  Nothing has
    # been written to .bss yet, so the stack is safe to include.
    movl $__bss_start, %edi
    movl $__bss_end, %eax             # linker symbols: resolved at link time
    subl %edi, %eax                   # ecx = __bss_end - __bss_start
    movl %eax, %ecx
    xorl %eax, %eax
    rep stosb

    # Save the Multiboot2 magic (EAX) and info pointer (EBX) for the 64-bit
    # handoff.  The slots live in .bss, so this must happen after zeroing.
    movl %esi, magic_save
    movl %ebx, mbi_save

    # Build identity page tables: first 4 GiB in 2 MiB pages.
    #   PML4[0] -> PDPT;  PDPT[0] -> PD;  PD = 512 x 2 MiB entries.
    # Everything (kernel, stack, framebuffers, PCI holes) stays reachable;
    # pmm.c only ever allocates from the first 4 GiB anyway.
    movl $pdpt, %eax
    orl  $0x003, %eax                 # present | writable
    movl %eax, pml4

    # PDPT[0..3] -> the four PDs (each PD maps 1 GiB via 512 x 2 MiB entries),
    # covering the full first 4 GiB.
    movl $pd, %eax
    orl  $0x003, %eax
    movl %eax, pdpt
    movl $pd, %eax
    addl $4096, %eax
    orl  $0x003, %eax
    movl %eax, pdpt+8
    movl $pd, %eax
    addl $8192, %eax
    orl  $0x003, %eax
    movl %eax, pdpt+16
    movl $pd, %eax
    addl $12288, %eax
    orl  $0x003, %eax
    movl %eax, pdpt+24

    movl $pd, %edi
    xorl %edx, %edx                   # entry value = address of this 2 MiB page
    movl $2048, %ecx                  # 4 page directories x 512 entries
1:  movl %edx, %eax
    orl  $0x083, %eax                 # present | writable | 2 MiB page (PS)
    movl %eax, (%edi)
    addl $0x200000, %edx
    addl $8, %edi
    decl %ecx
    jnz  1b

    # Enable PAE (required for long mode), then load CR3.
    movl %cr4, %eax
    orl  $0x00000020, %eax            # CR4.PAE
    movl %eax, %cr4

    movl $pml4, %eax
    movl %eax, %cr3

    # IA32_EFER.LME = 1  (MSR 0xC0000080, bit 8); keep the high half intact.
    movl $0xC0000080, %ecx
    rdmsr
    orl  $0x00000100, %eax
    wrmsr

    # CR0.PG = 1; keep caches write-back (clear CD/NW).
    movl %cr0, %eax
    andl $0x9FFFFFFF, %eax
    orl  $0x80000000, %eax
    movl %eax, %cr0

    # Load the 64-bit GDT (32-bit pseudo-descriptor: 16-bit limit + 32-bit
    # base), then far jump into 64-bit mode through the L=1 code selector.
    movl $gdt64_ptr, %eax
    lgdt (%eax)

    ljmp $0x08, $long_mode_entry

# ---------- 64-bit entry ----------
.code64
long_mode_entry:
    # Reload data segments with the 64-bit data descriptor.
    movl $0x10, %eax
    movl %eax, %ds
    movl %eax, %es
    movl %eax, %ss

    movq $stack_top, %rsp
    andq $-16, %rsp
    xorl %ebp, %ebp

    # kmain(uint64_t magic, uint64_t mbi): SysV args are RDI = magic,
    # RSI = info pointer (both zero-extended to 64 bits).
    movq $magic_save, %rax
    movl (%rax), %edi
    movq $mbi_save, %rax
    movl (%rax), %esi

    call kmain

    # kmain must not return; if it somehow does, halt.
1:  cli
    hlt
    jmp  1b

.size _start, . - _start

# ---------- 64-bit GDT ----------
.section .data
.align 16
gdt64:
    .quad 0x0000000000000000          # 0x00: null descriptor
    .quad 0x00209A0000000000          # 0x08: 64-bit code segment (L=1)
    .quad 0x0000920000000000          # 0x10: data segment
gdt64_end:

gdt64_ptr:
    .short gdt64_end - gdt64 - 1      # limit (16 bits)
    .quad gdt64                       # base (64-bit LGDT descriptor)

# ---------- Interrupt stubs (64-bit) ----------
.code64

# void idt_load(void *idtr): the pointer arrives in RDI (SysV ABI).
.global idt_load
idt_load:
    lidt (%rdi)
    ret

# C frame, low -> high:
#   [r15 r14 r13 r12 r11 r10 r9 r8 rdi rsi rbp rdx rcx rbx rax]
#   [vector] [error_code] [rip] [cs] [rflags] [rsp] [ss]

.macro PUSH_ALL
    push %r15
    push %r14
    push %r13
    push %r12
    push %r11
    push %r10
    push %r9
    push %r8
    push %rdi
    push %rsi
    push %rbp
    push %rdx
    push %rcx
    push %rbx
    push %rax
.endm

.macro POP_ALL
    pop %rax
    pop %rbx
    pop %rcx
    pop %rdx
    pop %rbp
    pop %rsi
    pop %rdi
    pop %r8
    pop %r9
    pop %r10
    pop %r11
    pop %r12
    pop %r13
    pop %r14
    pop %r15
.endm

.global irq0_handler
.extern timer_handler
irq0_handler:
    PUSH_ALL
    cld
    call timer_handler
    POP_ALL
    iretq

.global irq1_handler
.extern keyboard_handler
irq1_handler:
    PUSH_ALL
    cld
    call keyboard_handler
    POP_ALL
    iretq

# ---------- CPU exception handlers (vectors 0-31) ----------
# Vectors WITHOUT a hardware error code push a fake $0 first so the C frame
# always has [vector][error_code]; vectors WITH one push only $vec (the CPU
# already pushed the real error code above rip).

.macro ISR_NOERR num
.global isr\num
isr\num:
    push $0
    push $\num
    jmp isr_common
.endm

.macro ISR_ERR num
.global isr\num
isr\num:
    push $\num
    jmp isr_common
.endm

.extern exception_handler

.section .text
ISR_NOERR 0
ISR_NOERR 1
ISR_NOERR 2
ISR_NOERR 3
ISR_NOERR 4
ISR_NOERR 5
ISR_NOERR 6
ISR_NOERR 7
ISR_ERR   8
ISR_NOERR 9
ISR_ERR   10
ISR_ERR   11
ISR_ERR   12
ISR_ERR   13
ISR_ERR   14
ISR_NOERR 15
ISR_NOERR 16
ISR_ERR   17
ISR_NOERR 18
ISR_NOERR 19
ISR_NOERR 20
ISR_ERR   21
ISR_NOERR 22
ISR_NOERR 23
ISR_NOERR 24
ISR_NOERR 25
ISR_NOERR 26
ISR_NOERR 27
ISR_NOERR 28
ISR_ERR   29
ISR_ERR   30
ISR_NOERR 31

isr_common:
    PUSH_ALL
    cld
    mov %rsp, %rdi
    call exception_handler
    POP_ALL
    add $16, %rsp         # drop [vector][error_code]
    iretq

.section .data
.global isr_stub_table
isr_stub_table:
.irp i,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
    .quad isr\i
.endr
