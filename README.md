# VERUS

An x86-64 kernel mainly written in C and Assembly, booting as a
Multiboot2 payload in long mode.

## Current Features

- x86-64 kernel (long mode, Multiboot2 boot)
- C kernel source
- x86 Assembly boot code (32-bit entry switching to long mode)
- Makefile build system (works on Linux and macOS — see below)
- Linker script
- Page allocator + kernel heap with a host test suite
- Basic keyboard input, PIT, serial console
- QEMU testing

## Versions

- v0.1 — Initial Kernel
- v0.2 — Keyboard Input
- v0.2.5 — basic shell with commands
  

## Goals

- Hardware support
- Memory management
- Keyboard input
- An interactive shell
- Program execution
- More operating-system functionality over time

## Building

The makefile auto-detects the toolchain and works on both Linux and macOS.
It prefers the OSDev cross-compiler `x86_64-elf-*`; if that is not installed
it falls back to the host GNU toolchain (`x86_64-linux-gnu-gcc` + system
`as`/`ld`), which is enough on a stock Linux machine.

### Prerequisites

| Tool            | Linux                                        | macOS (Homebrew)                                  |
|-----------------|----------------------------------------------|---------------------------------------------------|
| Cross compiler  | `x86_64-elf-gcc` (optional, see note below)  | `brew install x86_64-elf-gcc x86_64-elf-binutils` |
| GRUB            | `grub-mkrescue` (e.g. `apt install grub-common grub-pc-bin xorriso`) | `brew install grub xorriso`          |
| Emulator        | `qemu-system-x86_64`                         | `brew install qemu`                               |

Note: on Linux the fallback toolchain (`x86_64-linux-gnu-gcc`) is used
automatically when `x86_64-elf-gcc` is absent, so no extra install is
required there. On macOS you must install `x86_64-elf-gcc` — the system
compiler cannot produce ELF objects.

### Commands

```bash
make            # build verus.elf
make iso        # build the bootable ISO (verus.iso)
make run        # build the ISO and boot it in QEMU (serial on stdio)
make clean      # remove build artifacts
make test       # host unit tests for pmm/heap (Linux only: gcc -m32)
```

You can force a toolchain explicitly, e.g. `make CC=x86_64-elf-gcc AS=x86_64-elf-as LD=x86_64-elf-ld`.

## Testing with QEMU

Verus can be tested using QEMU.

### Command

```bash
qemu-system-x86_64 -cdrom verus.iso -m 128 -serial stdio -display none -no-reboot
```

On boot you should see on the serial console:

```
[verus] kmain entered (long mode)
[verus] page allocator ready
[verus] boot sequence complete, entering shell loop
```

Press Ctrl-A then X (in the serial window) to quit QEMU.
