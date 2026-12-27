# 0.2.9: real clock and screen support for real PCs
- New `date` command (listed in `help`) reads the PC's hardware clock (`rtc.c`).
- `make run` gives QEMU your local time.
- `boot.s` asks GRUB for a framebuffer; `grub.cfg` loads the video modules.
- `fb.c` draws in 24-bit or 32-bit colour and picks the text size from the screen height.
- Framebuffers above 4 GiB or in other formats are rejected with a serial message.
- The QEMU/Bochs card is still preferred when present, so `res` keeps working in QEMU.

# What changed in this revision

## The bug behind "can't type after memtest"
`linker.ld` had a second `SECTIONS { _kernel_start = .; _kernel_end = .; }` block pasted
in. It set both symbols to 1 MiB, so the page allocator believed the kernel occupied
**zero** bytes and handed out its own code, data and stack. `memtest` then overwrote the
kernel. There is now one script, `_kernel_end` comes after `.bss`, and the build asserts it.
`pmm_init()` also refuses to run if the bitmaps are not inside the kernel range.

## Other bugs fixed
- `boot.s`: the Multiboot header had one extra zero (trailing comma), shifting the
  video fields; flags now `0x7` so GRUB actually asks for a framebuffer.
- `kmain`: `if (!fb_init_bga()) fb_init(...)` was inverted (BGA returns 0 on success).
- `shell.c`: `memaddr` was registered twice; commands ran inside the keyboard interrupt.
  Keys are now queued and the shell runs in the main loop.
- `pic.c`: no delays between PIC writes (needed on real hardware).
- Stack: 64 KiB instead of 16 KiB, with a canary checked by the timer interrupt.
- IRQ/exception stubs clear the direction flag before calling C.
- BGA mode setting now checks video memory and reads the mode back, with fallbacks.

## Memory management (rewritten)
- `pmm.c`: bitmap page allocator for 4 GiB, separate "reserved" bitmap (reserved pages
  can never be freed), validates Multiboot magic, honours overlapping/reserved map
  entries, reserves kernel, boot info, modules, command line, framebuffer. Contiguous,
  aligned and ranged (DMA) allocation, zeroed pages, poison on free, `pmm_check()`.
- `heap.c`: growable heap (regions from the PMM, `heap_trim()` returns them), first-fit
  with split/coalesce, `krealloc` in place, `kmemalign`, overflow-safe `kcalloc`,
  header checksums + tail canaries, double-free / wild-pointer / overflow detection,
  0xCD/0xDD fill, caller tracking (`leaks`), `heap_check()`.
- `kstring.c`: memcpy/memmove/memset/memcmp/strlen/strcmp (GCC may call them itself).
- Shell: `mem`, `memmap`, `memtest`, `heapcheck`, `leaks`, `credits`.

## Fonts
All five replaced by bitmaps from open-licensed typefaces. See `FONTS.md`.

## Testing
`make test` (Linux, `gcc -m32`) runs the real `pmm.c`/`heap.c` against a fake Multiboot
memory map: 8,010 checks including 200,000 random heap operations, at -O0 and -O2.
The full kernel was compiled and linked here, but **not booted** (no QEMU available).

## 64-bit port (x86-64 long mode)

The kernel now runs as a 64-bit Multiboot2 payload.

- **Multiboot2**: new native tag walker (`kernel/multiboot.c`, `multiboot.h`). GRUB
  hands over EAX=0x36D76289 and a pointer to a tag-based info structure; the parser
  walks tags by `size` and understands cmdline, basic meminfo, mmap and framebuffer
  tags. The legacy MB1 structs are gone.
- **Memory manager**: `pmm.c`/`mem.c` consume the MB2 memory map (24-byte entries,
  `entry_size` honoured), reserve the whole MB2 structure, kernel image, command
  line and framebuffer, and refuse anything else. All addresses are 64-bit.
- **Boot**: `boot.s` switches to long mode with a PAE page table that identity-maps
  the first 4 GiB via 2 MiB pages (PDPT entries 0..3), loads a 64-bit GDT and IDT.
- **Interrupts**: 16-byte IDT gates, full `regs` frame (r15..rax, vector, error code,
  rip/cs/rflags/rsp/ss), exception handler prints the frame and CR2 on page faults;
  ISR stubs push/pop all registers and `iretq`. Verified empirically: a deliberate
  divide-by-zero reaches the handler and reports the faulting RIP.
- **Framebuffer**: `fb_init()` takes the parsed MB2 framebuffer tag; falls back to
  Bochs VBE/BGA when the loader offers no linear 32bpp framebuffer.
- **Tests**: `tests/host_test.c` builds a fake MB2 tag blob (cmdline, meminfo,
  5-entry mmap, framebuffer, end) instead of an MB1 struct; host tests stay 32-bit
  (`gcc -m32`) and align the stack at the raw `_start` entry. 8,018 checks pass at
  -O0 and -O2.
- **Verified**: `make` (clean), `make iso`, QEMU boot reaches "boot sequence
  complete, entering shell loop", `make test` green.

## Adjustable screen size
- New shell command `res`: `res` lists the sizes and shows the current one, `res <number>` picks
  a preset, `res <width> <height>` sets a custom size (width a multiple of 8, at least 640x400).
- Works when the display is the QEMU/Bochs (BGA) card, which is what Verus uses under QEMU and
  most VMs. The text grid is recomputed and the screen is cleared on every change.
- Sizes larger than the boot-time mode are refused (only that much video memory is reserved).
  If the card rejects a size, the previous size is restored.
- Where to tweak: `res_presets[]` (the list) and `RES_MIN_W`/`RES_MIN_H` in `kernel/fb.c`;
  `bga_modes[]` (first entry = default and maximum size).


## 0.3.0
- Nema 0.2 files, plus `mv`, `cp`, `df` and the `edit` line editor.
- Tab completes commands and file names.
- Nema is a RAM disk: files are lost on reboot.
