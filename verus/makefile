# Verus kernel -- 64-bit build (Multiboot2 ELF, x86-64 long mode).
#
# Toolchain: the makefile auto-detects the compiler.
#
#   1. Preferred: the OSDev cross-compiler `x86_64-elf-*` (gcc/as/ld).  It
#      produces plain ELF output and is available on BOTH Linux and macOS,
#      so the same makefile works everywhere:
#        - macOS:  brew install x86_64-elf-gcc x86_64-elf-binutils grub xorriso qemu
#        - Linux:  build from https://github.com/littlenine/x86_64-elf-toolchain
#                  or use any OSDev x86_64-elf package for your distro.
#
#   2. Fallback: the host GNU toolchain (Linux: x86_64-linux-gnu-gcc with
#      the system as/ld, which target x86_64 ELF directly).  This keeps
#      `make` working on a stock Linux box with no extra installs.
#
# Override explicitly with:  make CC=... AS=... LD=...

X86_64_ELF := $(shell command -v x86_64-elf-gcc >/dev/null 2>&1 && echo 1)

ifeq ($(X86_64_ELF),1)
  CC := x86_64-elf-gcc
  AS := x86_64-elf-as
  LD := x86_64-elf-ld
else
  CC := x86_64-linux-gnu-gcc
  AS := as
  LD := ld
endif

CFLAGS  = -ffreestanding -mno-red-zone -mgeneral-regs-only -mcmodel=small \
          -fno-pic -fno-pie -fno-stack-protector -nostdlib -O2 -Wall -Wextra -MMD -Ikernel
LDFLAGS = -m elf_x86_64 -T linker.ld -z max-page-size=0x1000 -nostdlib

OBJS = boot/boot.o kernel/serial.o kernel/kernel.o kernel/vga.o kernel/idt.o kernel/pic.o \
       kernel/keyboard.o kernel/shell.o kernel/pit.o kernel/mem.o \
       kernel/fb.o kernel/panic.o kernel/kstring.o kernel/multiboot.o \
       kernel/pmm.o kernel/heap.o kernel/memtest.o kernel/rtc.o \
       kernel/mono_font.o kernel/italic_font.o kernel/typewriter_font.o \
       kernel/chancery_font.o kernel/heavy_font.o \
       nema/nema.o nema/ramdisk.o

.PHONY: all run iso clean test nema-test

all: verus.elf

boot/boot.o: boot/boot.s
	$(AS) --64 boot/boot.s -o boot/boot.o

kernel/%.o: kernel/%.c
	$(CC) $(CFLAGS) -c $< -o $@

nema/%.o: nema/%.c
	$(CC) $(CFLAGS) -c $< -o $@

verus.elf: $(OBJS) linker.ld
	$(LD) $(LDFLAGS) -o verus.elf $(OBJS)

-include $(OBJS:.o=.d)

run: iso
	qemu-system-x86_64 -cdrom verus.iso -m 128 -serial stdio -rtc base=localtime

iso: verus.elf
	cp verus.elf isodir/boot/verus.elf
	grub-mkrescue -o verus.iso isodir

# Unit tests for the page allocator and heap: builds the real pmm.c/heap.c as
# a 32-bit host program (gcc -m32, raw int 0x80 syscalls).  Linux only; on
# macOS run them inside a Linux VM/container or skip them.
test:
	sh tests/run.sh -O0
	sh tests/run.sh -O2

# Nema tests run natively, on Linux or macOS.
nema-test:
	cc -Wall -Wextra -Ikernel tests/nema_test.c nema/nema.c nema/ramdisk.c -o tests/nema_host
	./tests/nema_host

clean:
	rm -f boot/*.o kernel/*.o kernel/*.d verus.elf verus.iso tests/host_test tests/nema_host nema/*.o nema/*.d