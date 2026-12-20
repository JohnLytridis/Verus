# Verus kernel -- 64-bit build (Multiboot2 ELF, x86-64 long mode).
#
# The host binutils target x86_64 directly, so plain as/ld work next to the
# cross gcc; no separate cross-binutils package is required.

CC  = x86_64-linux-gnu-gcc
AS  = as
LD  = ld

CFLAGS  = -ffreestanding -mno-red-zone -mgeneral-regs-only -mcmodel=small \
          -fno-pic -fno-pie -fno-stack-protector -nostdlib -O2 -Wall -Wextra -MMD
LDFLAGS = -m elf_x86_64 -T linker.ld -z max-page-size=0x1000 -nostdlib

OBJS = boot/boot.o kernel/serial.o kernel/kernel.o kernel/vga.o kernel/idt.o kernel/pic.o \
       kernel/keyboard.o kernel/shell.o kernel/pit.o kernel/mem.o \
       kernel/fb.o kernel/panic.o kernel/kstring.o kernel/multiboot.o \
       kernel/pmm.o kernel/heap.o kernel/memtest.o \
       kernel/mono_font.o kernel/italic_font.o kernel/typewriter_font.o \
       kernel/chancery_font.o kernel/heavy_font.o

.PHONY: all run iso clean test

all: verus.elf

boot/boot.o: boot/boot.s
	$(AS) --64 boot/boot.s -o boot/boot.o

kernel/%.o: kernel/%.c
	$(CC) $(CFLAGS) -c $< -o $@

verus.elf: $(OBJS) linker.ld
	$(LD) $(LDFLAGS) -o verus.elf $(OBJS)

-include $(OBJS:.o=.d)

run: iso
	qemu-system-x86_64 -cdrom verus.iso -m 128 -serial stdio

iso: verus.elf
	cp verus.elf isodir/boot/verus.elf
	grub-mkrescue -o verus.iso isodir

# Unit tests for the page allocator and heap: runs the real pmm.c/heap.c as a
# host (64-bit) program.
test:
	sh tests/run.sh -O0
	sh tests/run.sh -O2

clean:
	rm -f boot/*.o kernel/*.o kernel/*.d verus.elf verus.iso tests/host_test