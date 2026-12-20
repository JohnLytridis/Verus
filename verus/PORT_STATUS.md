# Port status

- Done: M1 boot, T1 MB2 parser, T2 pmm/mem, T3 casts, T4 64-bit IDT/ISRs, T5 full kmain, T6 MB2 host tests.
- Verified: builds clean, boots in QEMU to the shell loop, `make test` 8018/8018 at -O0 and -O2.
- Fixed along the way: PDPT mapped only 1 GiB; mmap tag entry_size read from wrong offset; test _start stack misalignment.
- Final step: CHANGES.md section appended (T7).