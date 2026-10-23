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

int fdt_chosen_initrd(uintptr_t fdt, uint64_t *start, uint64_t *end)
{
	if (!fdt_is_valid(fdt))
		return 0;

	uintptr_t p = fdt + be32(fdt + 8);		/* off_dt_struct */
	uintptr_t strings = fdt + be32(fdt + 12);	/* off_dt_strings */
	int depth = 0, in_chosen = 0;
	int found_start = 0, found_end = 0;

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
					found_end = 1;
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

void fdt_dump_memory(uintptr_t fdt)
{
	if (!fdt_is_valid(fdt))
		return;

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
				/* Print 64-bit base/size tuples */
				int ntuples = len / 16;
				for (int i = 0; i < ntuples && i < 2; i++) {
					uint64_t base = ((uint64_t)be32(val + i * 16) << 32) | be32(val + i * 16 + 4);
					uint64_t size = ((uint64_t)be32(val + i * 16 + 8) << 32) | be32(val + i * 16 + 12);
					con_hex2("FDT MEM", "base", (uint32_t)base, "size", (uint32_t)size);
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

	uintptr_t p = fdt + be32(fdt + 8);
	uintptr_t strings = fdt + be32(fdt + 12);
	int depth = 0, in_res_root = 0, in_res_child = 0;
	char cur_child[32];
	cur_child[0] = 0;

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
				int i = 0;
				while (name[i] && i < 31) {
					cur_child[i] = name[i];
					i++;
				}
				cur_child[i] = 0;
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

			if (in_res_child && streq(propname, "reg")) {
				if (len >= 16) {
					uint64_t base = ((uint64_t)be32(val) << 32) | be32(val + 4);
					uint64_t size = ((uint64_t)be32(val + 8) << 32) | be32(val + 12);
					con_hex2("RSV MEM", "base", (uint32_t)base, "size", (uint32_t)size);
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
