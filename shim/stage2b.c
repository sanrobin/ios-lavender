#include <stdint.h>
#include "console.h"
#include "fdt.h"

enum reg_index {
#define REG(label, operand) INDEX_##label,
#include "stage2b_regs.def"
#undef REG
	REG_COUNT
};

struct core_report {
	uint64_t done, faults;
	uint64_t value[REG_COUNT];
} __attribute__((aligned(128)));
_Static_assert(__builtin_offsetof(struct core_report, value) == 16, "secondary slot layout");
static volatile struct core_report reports[4];
extern int64_t start_gold(uint64_t target, volatile struct core_report *slot);

static uint64_t ticks(void)
{
	uint64_t value;
	__asm__ volatile("mrs %0, cntvct_el0" : "=r"(value));
	return value;
}

void stage2b_main(uintptr_t dtb)
{
	struct fdt_psci_info psci;
	uint64_t frequency;
	unsigned complete = 0;
	pstore_init();
	con_init(4);
	con_clear(DARK_BG);
	con_str("STAGE 2B", "GOLD ISA PROBE");
	if (!fdt_is_valid(dtb) || !fdt_get_psci(dtb, &psci) ||
	    psci.method[0] != 's' || psci.method[1] != 'm' ||
	    psci.method[2] != 'c' || psci.method[3]) {
		con_str("ABORT", "PSCI SMC not confirmed");
		return;
	}
	__asm__ volatile("mrs %0, cntfrq_el0" : "=r"(frequency));
	for (unsigned i = 0; i < 4; ++i) {
		uint64_t target = 0x100 + i;
		volatile struct core_report *slot = &reports[i];
		con_hex("TARGET", target);
		int64_t ret = start_gold(target, slot);
		con_hex("CPU_ON", ret);
		if (ret)
			continue;
		uint64_t start = ticks();
		while (!slot->done && ticks() - start < frequency * 3)
			__asm__ volatile("yield");
		if (!slot->done) {
			con_str("ERROR", "core timed out");
			continue;
		}
		__asm__ volatile("dmb sy" ::: "memory");
#define REG(label, operand) con_hex((slot->faults & (1ULL << INDEX_##label)) ? #label " TRAP ESR" : #label, slot->value[INDEX_##label]);
#include "stage2b_regs.def"
#undef REG
		if (!(slot->faults & (1ULL << INDEX_MPIDR)) &&
		    (slot->value[INDEX_MPIDR] & 0xff00ffffffULL) == target)
			++complete;
	}
	con_hex("AFFINITY MATCHES", complete);
	con_str("STAGE 2B", "END");
	con_flush_fb();
}
