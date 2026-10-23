#pragma once
#include <stdint.h>

int fdt_is_valid(uintptr_t fdt);
int fdt_chosen_initrd(uintptr_t fdt, uint64_t *start, uint64_t *end);
void fdt_dump_memory(uintptr_t fdt);
void fdt_dump_reserved_mem(uintptr_t fdt);
