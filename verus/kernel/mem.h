#ifndef MEM_H

#include <stdint.h>
#define MEM_H

void mem_init(uint64_t magic, uint64_t mbi_addr);
int mem_valid(void);
unsigned int mem_lower_kb(void);
unsigned int mem_upper_kb(void);

#endif