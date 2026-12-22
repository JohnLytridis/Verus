#!/bin/sh
# Builds host_test.c against the real kernel sources and runs it.  Needs a 32-bit capable gcc.
set -e
cd "$(dirname "$0")"
OPT="${1:--O0}"
K=../kernel
gcc -m32 $OPT -g -ffreestanding -fno-stack-protector -nostdlib -static -fno-pie -no-pie -fcf-protection=none \
    -Wall -Wextra -DVERUS_HOST_TEST \
    -Wl,--defsym=_kernel_start=0x100000 -Wl,--defsym=_kernel_end=0x110000 -Wl,-e,_start \
    host_test.c $K/pmm.c $K/heap.c $K/kstring.c $K/multiboot.c -o host_test
./host_test
