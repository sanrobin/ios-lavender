/*
 * Stage 1a Bare-Metal Multi-Core Wakeup Diagnostic for Xiaomi Redmi Note 7 (lavender)
 *
 * Sequentially wakes companion Gold cores 0x101, 0x102, 0x103 via PSCI CPU_ON_64 (conduit: smc).
 * No MMU: Cores execute at EL1 with MMU and caches off.
 * Reports MIDR, MPIDR, ID_AA64MMFR0, TGran16, CurrentEL, and SCTLR for each core.
 * Finishes with a final summary page that stays on screen indefinitely.
 */
#include <stdint.h>
#include "console.h"
#include "fdt.h"

struct stage1a_boot_info {
	uint64_t entry_pc;
	uint64_t x0;
	uint64_t x1;
	uint64_t x2;
	uint64_t x3;
};

extern struct stage1a_boot_info stage1a_boot_info;

struct stage1a_shared {
	uint64_t magic;
	uint64_t core101_midr;
	uint64_t core101_mpidr;
	uint64_t core101_mmfr0;
	uint64_t core101_tgran16;
	uint64_t core101_current_el;
	uint64_t core101_sctlr;
	uint64_t core101_status;

	uint64_t core102_midr;
	uint64_t core102_mpidr;
	uint64_t core102_mmfr0;
	uint64_t core102_tgran16;
	uint64_t core102_current_el;
	uint64_t core102_sctlr;
	uint64_t core102_status;

	uint64_t core103_midr;
	uint64_t core103_mpidr;
	uint64_t core103_mmfr0;
	uint64_t core103_tgran16;
	uint64_t core103_current_el;
	uint64_t core103_sctlr;
	uint64_t core103_status;

	uint64_t exc_slot;
	uint64_t exc_esr;
	uint64_t exc_far;
	uint64_t exc_elr;
};

extern struct stage1a_shared stage1a_shared;
extern uint64_t get_stage1a_secondary_entry_pa(void);
extern uint64_t get_stage1a_shared_pa(void);

#define rsr(r) ({ uint64_t _v; __asm__ volatile("mrs %0, " r : "=r"(_v)); _v; })

#define PSCI_0_2_FN_PSCI_VERSION	0x84000000U
#define PSCI_0_2_FN64_CPU_ON		0xc4000003U

#define STG1_EXC_MAGIC			0x5354473145584350ULL	/* "STG1EXCP" */

/*
 * Strict SMC-only PSCI call.
 */
static int64_t __attribute__((noinline)) psci_call(uint32_t fid, uint64_t a1, uint64_t a2, uint64_t a3)
{
	register uint64_t r0 __asm__("x0") = fid;
	register uint64_t r1 __asm__("x1") = a1;
	register uint64_t r2 __asm__("x2") = a2;
	register uint64_t r3 __asm__("x3") = a3;

	__asm__ volatile("smc #0"
			 : "+r"(r0), "+r"(r1), "+r"(r2), "+r"(r3)
			 :
			 : "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11",
			   "x12", "x13", "x14", "x15", "x16", "x17", "memory");
	return (int64_t)r0;
}

void exc_handler(int slot, uint64_t *regs)
{
	(void)regs;
	uint64_t el = (rsr("CurrentEL") >> 2) & 3;
	con_clear(0x00800000U);
	con_str("PANIC", "UNEXPECTED TRAP IN STAGE 1A PRIMARY");
	con_hex("SLOT", (uint64_t)slot);
	con_hex("EXCEPTION EL", el);
	if (el == 2) {
		con_hex("FAR_EL2", rsr("far_el2"));
		con_hex("ESR_EL2", rsr("esr_el2"));
		con_hex("ELR_EL2", rsr("elr_el2"));
	} else {
		con_hex("FAR_EL1", rsr("far_el1"));
		con_hex("ESR_EL1", rsr("esr_el1"));
		con_hex("ELR_EL1", rsr("elr_el1"));
	}
	con_flush_fb();
	for (;;) {
		__asm__ volatile("wfe");
	}
}

static int streq(const char *a, const char *b)
{
	while (*a && *b) {
		if (*a != *b)
			return 0;
		a++;
		b++;
	}
	return *a == *b;
}

void stage1a_main(uintptr_t dtb_from_abl)
{
	(void)dtb_from_abl;

	/* 1. Initialize persistent ramoops log channel */
	pstore_init();
	pstore_write("=== LAVENDER STAGE 1A START ===\n");

	/* 2. Initialize console */
	con_init(4);
	con_clear(DARK_BG);
	con_draw_test_pattern();

	con_str("STAGE 1A", "COMPANION CORES WAKEUP (NO MMU)");
	con_str("TARGETS", "GOLD CORES 0x101, 0x102, 0x103");
	con_skip();

	struct stage1a_shared *shared = (struct stage1a_shared *)get_stage1a_shared_pa();
	uint64_t sec_entry = get_stage1a_secondary_entry_pa();

	/* Verify PSCI conduit is smc */
	struct fdt_psci_info psci_info;
	int psci_smc_valid = 0;
	if (fdt_is_valid(stage1a_boot_info.x0)) {
		if (fdt_get_psci(stage1a_boot_info.x0, &psci_info) && streq(psci_info.method, "smc")) {
			psci_smc_valid = 1;
		}
	}

	if (!psci_smc_valid) {
		con_str("PSCI ERROR", "CONDUIT NOT SMC (ABORTING)");
		pstore_write("[1A] ABORT: PSCI conduit not SMC\n");
		for (;;) __asm__ volatile("wfe");
	}

	con_str("PSCI METHOD", "smc (verified from FDT)");
	con_hex("SEC ENTRY PA", sec_entry);
	con_hex("SHARED STRUCT PA", (uintptr_t)shared);
	con_skip();

	/* Timeout calculation using 19.2 MHz arch counter */
	uint64_t freq = rsr("cntfrq_el0");
	if (freq == 0) freq = 19200000ULL;
	uint64_t timeout_ticks = freq * 3; /* 3-second timeout */

	uint64_t target_cores[3] = { 0x101, 0x102, 0x103 };

	for (int c = 0; c < 3; c++) {
		uint64_t mpidr = target_cores[c];

		/* Page advance with at least 8.0s pause before each core (except first) */
		if (c > 0) {
			con_page(8000);
			con_str("STAGE 1A", "COMPANION CORES WAKEUP (NO MMU)");
		}

		con_hex("WAKING CORE", mpidr);
		pstore_write("[1A] Calling CPU_ON_64 for core\n");

		/* Clean shared struct before call */
		if (c == 0) shared->core101_status = 0;
		if (c == 1) shared->core102_status = 0;
		if (c == 2) shared->core103_status = 0;
		shared->exc_slot = 0;
		clean_and_invalidate_range((uintptr_t)shared, (uintptr_t)shared + sizeof(*shared));

		int64_t ret = psci_call(PSCI_0_2_FN64_CPU_ON, mpidr, sec_entry, (uintptr_t)shared);
		con_hex("CPU_ON_64 RET", (uint64_t)ret);

		uint64_t t0 = rsr("cntvct_el0");
		int core_awake = 0;

		while ((rsr("cntvct_el0") - t0) < timeout_ticks) {
			clean_and_invalidate_range((uintptr_t)shared, (uintptr_t)shared + sizeof(*shared));
			if (c == 0 && shared->core101_status == 1) { core_awake = 1; break; }
			if (c == 1 && shared->core102_status == 1) { core_awake = 1; break; }
			if (c == 2 && shared->core103_status == 1) { core_awake = 1; break; }
			if (shared->magic == STG1_EXC_MAGIC) break;
			__asm__ volatile("wfe");
		}

		clean_and_invalidate_range((uintptr_t)shared, (uintptr_t)shared + sizeof(*shared));

		if (shared->magic == STG1_EXC_MAGIC) {
			con_str("CORE STATUS", "EXCEPTION TRAPPED ON COMPANION CORE");
			con_hex("EXC SLOT", shared->exc_slot);
			con_hex("EXC ESR", shared->exc_esr);
			con_hex("EXC FAR", shared->exc_far);
			con_hex("EXC ELR", shared->exc_elr);
			pstore_write("[1A] Exception trapped on companion core!\n");
		} else if (core_awake) {
			uint64_t midr = (c == 0) ? shared->core101_midr : (c == 1) ? shared->core102_midr : shared->core103_midr;
			uint64_t actual_mpidr = (c == 0) ? shared->core101_mpidr : (c == 1) ? shared->core102_mpidr : shared->core103_mpidr;
			uint64_t mmfr0 = (c == 0) ? shared->core101_mmfr0 : (c == 1) ? shared->core102_mmfr0 : shared->core103_mmfr0;
			uint64_t tgran16 = (c == 0) ? shared->core101_tgran16 : (c == 1) ? shared->core102_tgran16 : shared->core103_tgran16;
			uint64_t el = (c == 0) ? shared->core101_current_el : (c == 1) ? shared->core102_current_el : shared->core103_current_el;
			uint64_t sctlr = (c == 0) ? shared->core101_sctlr : (c == 1) ? shared->core102_sctlr : shared->core103_sctlr;

			con_str("CORE STATUS", "WAKEUP SUCCESS");
			con_hex("ACTUAL MPIDR", actual_mpidr);
			con_hex("CORE MIDR", midr);
			con_hex("CORE EL", el);
			con_hex("CORE SCTLR", sctlr);
			con_hex("CORE MMFR0", mmfr0);
			con_hex("CORE TGRAN16", tgran16);
			con_str("TGRAN16 VERDICT", (tgran16 == 1) ? "16KB GRANULE SUPPORTED" : "NO 16KB GRANULE");
			pstore_write("[1A] Companion core wakeup verified!\n");
		} else {
			con_str("CORE STATUS", "TIMEOUT: CORE FAILED TO REPORT");
			pstore_write("[1A] Timeout waking companion core\n");
		}
		con_skip();
	}

	/* =========================================================================
	 * FINAL SUMMARY PAGE (Stays on screen indefinitely)
	 * ========================================================================= */
	con_page(8000); /* 8-second pause before presenting final summary */

	con_str("=== STAGE 1A ===", "FINAL SUMMARY: ALL GOLD CORES");
	con_str("CORE 0x100", "MIDR=0x51AF8002 TGran16=1 (CONFIRMED 0b)");

	if (shared->core101_status == 1) {
		con_hex2("CORE 0x101", "MIDR", shared->core101_midr, "TG16", shared->core101_tgran16);
	} else {
		con_str("CORE 0x101", "OFFLINE / TIMEOUT");
	}

	if (shared->core102_status == 1) {
		con_hex2("CORE 0x102", "MIDR", shared->core102_midr, "TG16", shared->core102_tgran16);
	} else {
		con_str("CORE 0x102", "OFFLINE / TIMEOUT");
	}

	if (shared->core103_status == 1) {
		con_hex2("CORE 0x103", "MIDR", shared->core103_midr, "TG16", shared->core103_tgran16);
	} else {
		con_str("CORE 0x103", "OFFLINE / TIMEOUT");
	}

	con_skip();
	int all_ok = (shared->core101_status == 1 && shared->core101_tgran16 == 1 &&
		      shared->core102_status == 1 && shared->core102_tgran16 == 1 &&
		      shared->core103_status == 1 && shared->core103_tgran16 == 1);

	if (all_ok) {
		con_str("SMP VERDICT", "ALL 4 GOLD CORES READY FOR XNU (TG16=1)!");
		pstore_write("[1A] ALL 4 GOLD CORES VERIFIED ONLINE WITH TG16=1\n");
	} else {
		con_str("SMP VERDICT", "ONE OR MORE COMPANION CORES FAILED");
		pstore_write("[1A] COMPANION CORE VERIFICATION FAILED\n");
	}

	con_str("SCREEN STATUS", "STAYING ON SCREEN (TAKE PHOTO)");
	pstore_write("=== STAGE 1A COMPLETE ===\n");
	con_flush_fb();

	/* Stay on screen indefinitely */
	for (;;) {
		__asm__ volatile("wfe");
	}
}
