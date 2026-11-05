#pragma once
#include <stdint.h>

struct fdt_psci_info {
	char compatible[64];
	char method[16];
	uint32_t cpu_on_fid;
	uint32_t cpu_off_fid;
	uint32_t cpu_suspend_fid;
};

int fdt_is_valid(uintptr_t fdt);
uint32_t fdt_totalsize(uintptr_t fdt);
int fdt_chosen_initrd(uintptr_t fdt, uint64_t *start, uint64_t *end);
void fdt_dump_memory(uintptr_t fdt);
void fdt_dump_reserved_mem(uintptr_t fdt);
int fdt_get_psci(uintptr_t fdt, struct fdt_psci_info *psci);
void fdt_dump_cpus(uintptr_t fdt);
