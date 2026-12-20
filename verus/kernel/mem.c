#include "mem.h"
#include "multiboot.h"

static int valid = 0;
static unsigned int lower_kb = 0;
static unsigned int upper_kb = 0;

void mem_init(uint64_t magic, uint64_t mbi_addr) {
    if (magic != MB2_MAGIC || !mbi_addr) {
        return;
    }
    mb2_info_t mb2;
    if (mb2_parse(mbi_addr, &mb2) != 0) {
        return;
    }
    if (mb2.has_meminfo) {
        lower_kb = mb2.mem_lower_kib;
        upper_kb = mb2.mem_upper_kib;
        valid = 1;
    }
}

int mem_valid(void) {
    return valid;
}

unsigned int mem_lower_kb(void) {
    return lower_kb;
}

unsigned int mem_upper_kb(void) {
    return upper_kb;
}