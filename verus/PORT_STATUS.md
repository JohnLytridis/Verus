# Port status

- Done: M1 boot, T1 MB2 parser, T2 pmm/mem MB2 port. Builds clean (warnings remain).
- Next: T3 pointer-cast cleanup (heap/pmm/memtest/idt/fb), then T4 64-bit IDT+ISRs.
- Known: fb.c fb_base()/fb_bytes() return uint32 (widen in T3); host_test still fakes MB1 (T6).