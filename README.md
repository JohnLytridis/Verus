# VERUS

A 64-bit (x86-64) kernel mainly written in C and Assembly.

## Current Features

- 64-bit long mode, booted with Multiboot2
- C kernel with x86-64 Assembly boot code
- Keyboard input and a basic shell
- Memory management (page allocator and heap)
- Adjustable screen size with the `res` command
- Multiple fonts
- Serial console

## Versions

- v0.1 — Initial Kernel
- v0.2 — Keyboard Input
- v0.2.5 — Basic shell with commands
- v0.2.6 — More commands and bug fixes
- v0.2.7 — Memory management, open fonts
- v0.2.8 — 64-bit port, adjustable screen size
- v0.2.9 — Screen fix for real PCs, license changed to PolyForm Noncommercial
- 
## Goals

- Hardware support
- Program execution
- More operating-system functionality over time

## Testing

You need `x86_64-elf-gcc`, `x86_64-elf-binutils`, `grub-mkrescue`, `xorriso` and QEMU.

```bash
cd verus
make run
```

To use another VM, run `make iso` and boot `verus.iso`.
