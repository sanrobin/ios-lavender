/*
 * Stage 0 Flattened Device Tree parser for lavender
 * Inspects /chosen for linux,initrd-start/end, /memory for banks,
 * and /reserved-memory for fixed firmware regions.
 * Strictly avoids printing bootargs or serial numbers on screen.
 */
#include "fdt.h"
#include "console.h"

#define FDT_MAGIC	0xd00dfeed
#define FDT_BEGIN_NODE	1
#define FDT_END_NODE	2
#define FDT_PROP	3
#define FDT_NOP		4
#define FDT_END		9

static inline uint32_t be32(uintptr_t a)
{
	return __builtin_bswap32(*(volatile uint32_t *)a);
}

static int streq(const char *a, const char *b)
{
	while (*a && *a == *b)
		a++, b++;
	return *a == *b;
}

static int strstarts(const char *s, const char *prefix)
{
	while (*prefix) {
		if (*s++ != *prefix++)
			return 0;
	}
	return 1;
}

static uintptr_t align4(uintptr_t a)
{
	return (a + 3) & ~3UL;
}

static uintptr_t skip_str(uintptr_t p)
{
	while (*(volatile char *)p)
		p++;
	return p + 1;
}

int fdt_is_valid(uintptr_t fdt)
{
	if (!fdt || (fdt & 3))
		return 0;
	return be32(fdt) == FDT_MAGIC;
}

uint32_t fdt_totalsize(uintptr_t fdt)
{
	if (!fdt_is_valid(fdt))
		return 0;
	return be32(fdt + 4);
}

int fdt_chosen_initrd(uintptr_t fdt, uint64_t *start, uint64_t *end)
{
	if (!fdt_is_valid(fdt))
		return 0;

	uintptr_t p = fdt + be32(fdt + 8);		/* off_dt_struct */
	uintptr_t strings = fdt + be32(fdt + 12);	/* off_dt_strings */
	int depth = 0, in_chosen = 0;
	int found_start = 0;

	for (;;) {
		uint32_t tok = be32(p);
		p += 4;
		switch (tok) {
		case FDT_BEGIN_NODE: {
			const char *name = (const char *)p;
			depth++;
			in_chosen = (depth == 2 && streq(name, "chosen"));
			p = align4(skip_str(p));
			break;
		}
		case FDT_END_NODE:
			if (in_chosen)
				return found_start;
			depth--;
			break;
		case FDT_PROP: {
			uint32_t len = be32(p), nameoff = be32(p + 4);
			uintptr_t val = p + 8;
			const char *propname = (const char *)(strings + nameoff);

			if (in_chosen) {
				if (streq(propname, "linux,initrd-start")) {
					if (len == 4)
						*start = be32(val);
					else if (len == 8)
						*start = ((uint64_t)be32(val) << 32) | be32(val + 4);
					found_start = 1;
				} else if (streq(propname, "linux,initrd-end")) {
					if (len == 4)
						*end = be32(val);
					else if (len == 8)
						*end = ((uint64_t)be32(val) << 32) | be32(val + 4);
				}
			}
			p = align4(val + len);
			break;
		}
		case FDT_NOP:
			break;
		default:
			return found_start;
		}
	}
}

static void str_copy(char *dst, const char *src, int max_len)
{
	int i = 0;
	while (src[i] && i < max_len - 1) {
		dst[i] = src[i];
		i++;
	}
	dst[i] = 0;
}

static void fdt_get_root_cells(uintptr_t fdt, uint32_t *addr_cells, uint32_t *size_cells)
{
	*addr_cells = 2;
	*size_cells = 2;
	if (!fdt_is_valid(fdt))
		return;

	uintptr_t p = fdt + be32(fdt + 8);
	uintptr_t strings = fdt + be32(fdt + 12);
	int depth = 0;

	for (;;) {
		uint32_t tok = be32(p);
		p += 4;
		switch (tok) {
		case FDT_BEGIN_NODE:
			depth++;
			p = align4(skip_str(p));
			break;
		case FDT_END_NODE:
			depth--;
			if (depth <= 0)
				return;
			break;
		case FDT_PROP: {
			uint32_t len = be32(p), nameoff = be32(p + 4);
			uintptr_t val = p + 8;
			const char *propname = (const char *)(strings + nameoff);
			if (depth == 1) {
				if (streq(propname, "#address-cells") && len >= 4)
					*addr_cells = be32(val);
				else if (streq(propname, "#size-cells") && len >= 4)
					*size_cells = be32(val);
			}
			p = align4(val + len);
			break;
		}
		case FDT_NOP:
			break;
		default:
			return;
		}
	}
}

void fdt_dump_memory(uintptr_t fdt)
{
	if (!fdt_is_valid(fdt))
		return;

	uint32_t root_addr_cells = 2, root_size_cells = 2;
	fdt_get_root_cells(fdt, &root_addr_cells, &root_size_cells);

	uintptr_t p = fdt + be32(fdt + 8);
	uintptr_t strings = fdt + be32(fdt + 12);
	int depth = 0, in_memory = 0;

	for (;;) {
		uint32_t tok = be32(p);
		p += 4;
		switch (tok) {
		case FDT_BEGIN_NODE: {
			const char *name = (const char *)p;
			depth++;
			in_memory = (depth == 2 && strstarts(name, "memory"));
			p = align4(skip_str(p));
			break;
		}
		case FDT_END_NODE:
			if (in_memory)
				in_memory = 0;
			depth--;
			if (depth <= 0)
				return;
			break;
		case FDT_PROP: {
			uint32_t len = be32(p), nameoff = be32(p + 4);
			uintptr_t val = p + 8;
			const char *propname = (const char *)(strings + nameoff);

			if (in_memory && streq(propname, "reg")) {
				uint32_t entry_size = (root_addr_cells + root_size_cells) * 4;
				int ntuples = len / entry_size;
				for (int i = 0; i < ntuples && i < 4; i++) {
					uintptr_t cur = val + i * entry_size;
					uint64_t base = 0, size = 0;
					if (root_addr_cells == 2) {
						base = ((uint64_t)be32(cur) << 32) | be32(cur + 4);
						cur += 8;
					} else {
						base = be32(cur);
						cur += 4;
					}
					if (root_size_cells == 2) {
						size = ((uint64_t)be32(cur) << 32) | be32(cur + 4);
					} else {
						size = be32(cur);
					}
					con_hex2("FDT MEM", "base", base, "size", size);
				}
			}
			p = align4(val + len);
			break;
		}
		case FDT_NOP:
			break;
		default:
			return;
		}
	}
}

void fdt_dump_reserved_mem(uintptr_t fdt)
{
	if (!fdt_is_valid(fdt))
		return;

	uint32_t root_addr_cells = 2, root_size_cells = 2;
	fdt_get_root_cells(fdt, &root_addr_cells, &root_size_cells);

	uintptr_t p = fdt + be32(fdt + 8);
	uintptr_t strings = fdt + be32(fdt + 12);
	int depth = 0, in_res_root = 0, in_res_child = 0;
	uint32_t res_addr_cells = root_addr_cells;
	uint32_t res_size_cells = root_size_cells;

	for (;;) {
		uint32_t tok = be32(p);
		p += 4;
		switch (tok) {
		case FDT_BEGIN_NODE: {
			const char *name = (const char *)p;
			depth++;
			if (depth == 2 && strstarts(name, "reserved-memory")) {
				in_res_root = 1;
			} else if (depth == 3 && in_res_root) {
				in_res_child = 1;
			}
			p = align4(skip_str(p));
			break;
		}
		case FDT_END_NODE:
			if (depth == 3 && in_res_child)
				in_res_child = 0;
			if (depth == 2 && in_res_root)
				in_res_root = 0;
			depth--;
			if (depth <= 0)
				return;
			break;
		case FDT_PROP: {
			uint32_t len = be32(p), nameoff = be32(p + 4);
			uintptr_t val = p + 8;
			const char *propname = (const char *)(strings + nameoff);

			if (depth == 2 && in_res_root) {
				if (streq(propname, "#address-cells") && len >= 4)
					res_addr_cells = be32(val);
				else if (streq(propname, "#size-cells") && len >= 4)
					res_size_cells = be32(val);
			}

			if (in_res_child && streq(propname, "reg")) {
				uint32_t entry_size = (res_addr_cells + res_size_cells) * 4;
				if (len >= entry_size) {
					uintptr_t cur = val;
					uint64_t base = 0, size = 0;
					if (res_addr_cells == 2) {
						base = ((uint64_t)be32(cur) << 32) | be32(cur + 4);
						cur += 8;
					} else {
						base = be32(cur);
						cur += 4;
					}
					if (res_size_cells == 2) {
						size = ((uint64_t)be32(cur) << 32) | be32(cur + 4);
					} else {
						size = be32(cur);
					}
					con_hex2("RSV MEM", "base", base, "size", size);
				}
			}
			p = align4(val + len);
			break;
		}
		case FDT_NOP:
			break;
		default:
			return;
		}
	}
}

int fdt_get_psci(uintptr_t fdt, struct fdt_psci_info *psci)
{
	if (!fdt_is_valid(fdt))
		return 0;

	for (int i = 0; i < (int)sizeof(*psci); i++)
		((uint8_t *)psci)[i] = 0;

	uintptr_t p = fdt + be32(fdt + 8);
	uintptr_t strings = fdt + be32(fdt + 12);
	int depth = 0, in_psci = 0;
	int found = 0;

	for (;;) {
		uint32_t tok = be32(p);
		p += 4;
		switch (tok) {
		case FDT_BEGIN_NODE: {
			const char *name = (const char *)p;
			depth++;
			if (depth == 2 && streq(name, "psci")) {
				in_psci = 1;
				found = 1;
			}
			p = align4(skip_str(p));
			break;
		}
		case FDT_END_NODE:
			if (in_psci)
				return found;
			depth--;
			if (depth <= 0)
				return found;
			break;
		case FDT_PROP: {
			uint32_t len = be32(p), nameoff = be32(p + 4);
			uintptr_t val = p + 8;
			const char *propname = (const char *)(strings + nameoff);

			if (in_psci) {
				if (streq(propname, "compatible")) {
					str_copy(psci->compatible, (const char *)val, sizeof(psci->compatible));
				} else if (streq(propname, "method")) {
					str_copy(psci->method, (const char *)val, sizeof(psci->method));
				} else if (streq(propname, "cpu_on") && len >= 4) {
					psci->cpu_on_fid = be32(val);
				} else if (streq(propname, "cpu_off") && len >= 4) {
					psci->cpu_off_fid = be32(val);
				} else if (streq(propname, "cpu_suspend") && len >= 4) {
					psci->cpu_suspend_fid = be32(val);
				}
			}
			p = align4(val + len);
			break;
		}
		case FDT_NOP:
			break;
		default:
			return found;
		}
	}
}

void fdt_dump_cpus(uintptr_t fdt)
{
	if (!fdt_is_valid(fdt))
		return;

	uintptr_t p = fdt + be32(fdt + 8);
	uintptr_t strings = fdt + be32(fdt + 12);
	int depth = 0, in_cpus = 0, in_cpu_child = 0;
	uint32_t cpus_addr_cells = 1;
	uint64_t cur_reg = 0;
	char cur_enable[32] = {0};
	char cur_name[32] = {0};

	for (;;) {
		uint32_t tok = be32(p);
		p += 4;
		switch (tok) {
		case FDT_BEGIN_NODE: {
			const char *name = (const char *)p;
			depth++;
			if (depth == 2 && streq(name, "cpus")) {
				in_cpus = 1;
			} else if (depth == 3 && in_cpus && strstarts(name, "cpu@")) {
				in_cpu_child = 1;
				str_copy(cur_name, name, sizeof(cur_name));
				cur_reg = 0;
				cur_enable[0] = 0;
			}
			p = align4(skip_str(p));
			break;
		}
		case FDT_END_NODE:
			if (depth == 3 && in_cpu_child) {
				in_cpu_child = 0;
				con_hex2(cur_name, "reg", cur_reg, "psci", streq(cur_enable, "psci") ? 1 : 0);
			}
			if (depth == 2 && in_cpus)
				in_cpus = 0;
			depth--;
			if (depth <= 0)
				return;
			break;
		case FDT_PROP: {
			uint32_t len = be32(p), nameoff = be32(p + 4);
			uintptr_t val = p + 8;
			const char *propname = (const char *)(strings + nameoff);

			if (depth == 2 && in_cpus) {
				if (streq(propname, "#address-cells") && len >= 4)
					cpus_addr_cells = be32(val);
			} else if (in_cpu_child) {
				if (streq(propname, "reg")) {
					if (cpus_addr_cells == 2 && len >= 8)
						cur_reg = ((uint64_t)be32(val) << 32) | be32(val + 4);
					else if (len >= 4)
						cur_reg = be32(val);
				} else if (streq(propname, "enable-method")) {
					str_copy(cur_enable, (const char *)val, sizeof(cur_enable));
				}
			}
			p = align4(val + len);
			break;
		}
		case FDT_NOP:
			break;
		default:
			return;
		}
	}
}

