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
