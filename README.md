# VERUS — Unstable branch

A 64-bit (x86-64) kernel mainly written in C and Assembly.

> **Unstable:** newer versions and merges usually land here first. It may crash or fail to build. For the stable version, use `main`.

## Current Features

- 64-bit long mode, booted with Multiboot2
- C kernel with x86-64 Assembly boot code
- Keyboard input and a basic shell
- Memory management (page allocator and heap)
- Adjustable screen size with the `res` command
- Multiple fonts
- Nema filesystem on a RAM disk (files are lost on reboot)
- File commands: `ls`, `touch`, `cat`, `write`, `append`, `rm`, `mv`, `cp`, `edit`, `df`
- Tab completion and command history
- Serial console

## How this branch works

1. New versions and merges are added to `unstable`.
2. They are built and tested.
3. Once they work well, they are merged into `main`.

## Versions

- v0.1 — Initial Kernel
- v0.2 — Keyboard Input
- v0.2.5 — Basic shell with commands
- v0.2.6 — More commands and bug fixes
- v0.2.7 — Memory management, open fonts
- v0.2.8 — 64-bit port, adjustable screen size
- v0.2.9 — Screen fix for real PCs, license changed to PolyForm Noncommercial
- v0.3.0 — Nema files, text editor, tab completion

## Goals

- Folders and saving to a real disk
- Hardware support
- Program execution
- More operating-system functionality over time

## Testing

You need `x86_64-elf-gcc`, `x86_64-elf-binutils`, `grub-mkrescue`, `xorriso` and QEMU.

```bash
git switch unstable
cd verus
make run
```

To use another VM, run `make iso` and boot `verus.iso`.

Found a bug? Open an issue and say that you were on `unstable`.

## License

Verus is licensed under [PolyForm Noncommercial 1.0.0](LICENSE).
Releases published under GPL 2.0 remain available under GPL 2.0.
The fonts have their own licenses (OFL-1.1 and GUST): see `verus/LICENSES/` and `verus/FONTS.md`.
