CC = i386-elf-gcc
AS = i386-elf-as
LD = i386-elf-ld

CFLAGS  = -m32 -ffreestanding -fno-stack-protector -nostdlib -Wall -Wextra -MMD
LDFLAGS = -m elf_i386 -T linker.ld -z max-page-size=0x1000

OBJS = boot/boot.o kernel/kernel.o kernel/vga.o kernel/idt.o kernel/pic.o \
       kernel/keyboard.o kernel/shell.o kernel/pit.o kernel/mem.o \
       kernel/fb.o kernel/panic.o kernel/kstring.o \
       kernel/pmm.o kernel/heap.o kernel/memtest.o \
       kernel/mono_font.o kernel/italic_font.o kernel/typewriter_font.o \
       kernel/chancery_font.o kernel/heavy_font.o

.PHONY: all run iso clean test

all: verus.bin

boot/boot.o: boot/boot.s
	$(AS) --32 boot/boot.s -o boot/boot.o

kernel/%.o: kernel/%.c
	$(CC) $(CFLAGS) -c $< -o $@

verus.bin: $(OBJS) linker.ld
	$(LD) $(LDFLAGS) -o verus.bin $(OBJS)

-include $(OBJS:.o=.d)

run: verus.bin
	qemu-system-i386 -kernel verus.bin -m 128 -display cocoa,zoom-to-fit=on

iso: verus.bin
	cp verus.bin isodir/boot/verus.bin
	grub-mkrescue -o verus.iso isodir

# Unit tests for the page allocator and heap: runs the real pmm.c/heap.c as a
# 32-bit Linux program (needs a Linux machine with gcc -m32; not for macOS).
test:
	sh tests/run.sh -O0
	sh tests/run.sh -O2

clean:
	rm -f boot/*.o kernel/*.o kernel/*.d verus.bin verus.iso tests/host_test
