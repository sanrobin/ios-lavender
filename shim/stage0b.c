/*
 * Stage 0b Bare-Metal Diagnostic Entry for Xiaomi Redmi Note 7 (lavender)
 *
 * Diagnostic Focus:
 * 1. Boot Core Expanded Architectural Registers:
 *    - ID_AA64PFR0_EL1, ID_AA64MMFR0/1/2_EL1 (decode PARange, TGran4/16/64).
 *    - CTR_EL0, CLIDR_EL1, CNTFRQ_EL0, CNTVCT_EL0 twice (prove timer runs).
 * 2. FDT & PSCI Probing:
 *    - /psci node: compatible, method ("smc" / "hvc"), function IDs.
 *    - /cpus/cpu@* nodes: reg, enable-method.
 *    - PSCI_VERSION (0x84000000) call using detected conduit.
 * 3. Gold Core (Kryo 260 Gold / Cortex-A73 derivative) Bringup:
 *    - ONE CPU_ON_64 (0xC4000003) call for cpu@100 (reg 0x100).
 *    - Physical PC-relative entry (secondary_entry) with shared struct pointer.
 *    - Secondary core reads CurrentEL, MIDR, MPIDR, MMFR0/1/2 (TGran16!), ISAR0/1, SCTLR.
 *    - Aligned plain stores only (Device memory rule, MMU off, no exclusive instructions).
 *    - Cache maintenance to PoC (dc civac + dsb sy), sev, park in wfe.
 * 4. Bounded timeout on primary core (~3 seconds via CNTVCT_EL0).
 * 5. Mirroring all output to ramoops pstore (0xa0000000, 2 MB console zone).
 */
#include <stdint.h>
#include "console.h"
#include "fdt.h"

struct boot_info {
	uint64_t entry_pc;
	uint64_t x0;
	uint64_t x1;
	uint64_t x2;
	uint64_t x3;
};

extern struct boot_info stage0b_boot_info;

struct stage0b_shared {
	uint64_t magic;          /* 0x00: 0x5354473042474c44 ("STG0BGLD") or 0x5354473042455843 ("STG0BEXC") */
	uint64_t current_el;     /* 0x08 */
	uint64_t midr;           /* 0x10 */
	uint64_t mpidr;          /* 0x18 */
	uint64_t sctlr;          /* 0x20 */
	uint64_t mmfr0;          /* 0x28 */
	uint64_t mmfr1;          /* 0x30 */
	uint64_t mmfr2;          /* 0x38 */
	uint64_t isar0;          /* 0x40 */
	uint64_t isar1;          /* 0x48 */
	uint64_t daif;           /* 0x50 */
	uint64_t cntvct;         /* 0x58 */
	uint64_t exc_slot;       /* 0x60 */
	uint64_t exc_esr;        /* 0x68 */
	uint64_t exc_far;        /* 0x70 */
	uint64_t exc_elr;        /* 0x78 */
};

#define STG0B_GOLD_MAGIC	0x5354473042474c44ULL	/* "STG0BGLD" */
#define STG0B_EXC_MAGIC		0x5354473042455843ULL	/* "STG0BEXC" */

#define FDT_TIMER_CLK_FREQ	0x124f800ULL		/* 19.2 MHz from live.dts timer / xo_board */

extern uint64_t get_secondary_entry_pa(void);
extern uint64_t get_shared_struct_pa(void);

#define rsr(r) ({ uint64_t _v; __asm__ volatile("mrs %0, " r : "=r"(_v)); _v; })

#define PSCI_0_2_FN_PSCI_VERSION	0x84000000U
#define PSCI_0_2_FN64_CPU_ON		0xC4000003U

static int streq(const char *a, const char *b)
{
	while (*a && *a == *b)
		a++, b++;
	return *a == *b;
}

/*
 * Low-level PSCI invocation via SMC conduit.
 * Strict compliance: execute ONLY the conduit named by the /psci node ("smc").
 * Never fall through to hvc.
 */
static __attribute__((noinline)) int64_t psci_call(uint32_t fid, uint64_t a1, uint64_t a2, uint64_t a3)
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
	con_clear(0x00800000U); /* Maroon panic screen */
	con_str("PANIC", "UNEXPECTED EXCEPTION TRAP IN STAGE 0B");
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

void stage0b_main(uintptr_t dtb_from_abl)
{
	(void)dtb_from_abl;

	/* 1. Initialize persistent ramoops log channel at base 0xa0000000 (2 MB) */
	pstore_init();
	pstore_write("=== LAVENDER STAGE 0B START ===\n");

	/* 2. Initialize console with 4 bytes-per-pixel */
	con_init(4);
	con_clear(DARK_BG);

	/* 3. Draw RGBW calibration bars & alignment grid */
	con_draw_test_pattern();

	con_str("STAGE 0B", "LAVENDER HARDWARE DIAGNOSTIC");
	con_str("PHASE", "REGISTERS, PSCI, & GOLD CORE WAKE");
	con_skip();

	/* =========================================================================
	 * PHASE 1: Boot Core Expanded Read-Only Registers
	 * ========================================================================= */
	pstore_write("[0B:1] BOOT CORE REGISTERS\n");
	con_str("PHASE 1", "BOOT CORE EXPANDED REGISTERS");

	uint64_t el = (rsr("CurrentEL") >> 2) & 3;
	uint64_t daif = rsr("DAIF");
	uint64_t midr = rsr("MIDR_EL1");
	uint64_t mpidr = rsr("MPIDR_EL1");
	uint64_t sctlr = (el == 2) ? rsr("SCTLR_EL2") : rsr("SCTLR_EL1");

	uint64_t pfr0 = rsr("ID_AA64PFR0_EL1");
	uint64_t mmfr0 = rsr("ID_AA64MMFR0_EL1");
	uint64_t mmfr1 = rsr("ID_AA64MMFR1_EL1");
	uint64_t mmfr2 = rsr("ID_AA64MMFR2_EL1");
	uint64_t isar0 = rsr("ID_AA64ISAR0_EL1");
	uint64_t isar1 = rsr("ID_AA64ISAR1_EL1");
	uint64_t ctr = rsr("CTR_EL0");
	uint64_t clidr = rsr("CLIDR_EL1");
	uint64_t cntfrq = rsr("CNTFRQ_EL0");

	/* Test CNTVCT_EL0 timer progression */
	uint64_t vct0 = rsr("CNTVCT_EL0");
	for (volatile int i = 0; i < 50000; i++) {
		__asm__ volatile("nop");
	}
	uint64_t vct1 = rsr("CNTVCT_EL0");
	uint64_t vct_delta = vct1 - vct0;

	/* Decode MMFR0 fields */
	uint32_t parange = (uint32_t)(mmfr0 & 0xf);
	uint32_t tgran4 = (uint32_t)((mmfr0 >> 28) & 0xf);
	uint32_t tgran64 = (uint32_t)((mmfr0 >> 24) & 0xf);
	uint32_t tgran16 = (uint32_t)((mmfr0 >> 20) & 0xf);
	uint32_t sctlr_c = (uint32_t)((sctlr >> 2) & 1);

	con_hex2("CPU CORE0", "EL", el, "DAIF", daif);
	con_hex2("CPU CORE0", "SCTLR", sctlr, "C_bit", sctlr_c);
	con_hex64("MPIDR_EL1", mpidr);
	con_hex("MIDR_EL1", midr);
	con_hex("ID_AA64PFR0", pfr0);
	con_hex("ID_AA64MMFR0", mmfr0);
	con_hex("ID_AA64MMFR1", mmfr1);
	con_hex("ID_AA64MMFR2", mmfr2);
	con_hex2("MMFR0 DECODE", "PARange", parange, "TGran16", tgran16);
	con_hex2("MMFR0 DECODE", "TGran4", tgran4, "TGran64", tgran64);
	con_hex("ID_AA64ISAR0", isar0);
	con_hex("ID_AA64ISAR1", isar1);
	uint64_t fdt_timer_freq = FDT_TIMER_CLK_FREQ;
	uint64_t eff_timer_freq = (cntfrq > 0) ? cntfrq : fdt_timer_freq;

	con_hex("CTR_EL0", ctr);
	con_hex("CLIDR_EL1", clidr);
	con_hex("CNTFRQ_EL0", cntfrq);
	con_hex("FDT_TIMER_FREQ", fdt_timer_freq);
	con_hex("EFF_TIMER_FREQ", eff_timer_freq);
	con_hex2("CNTVCT TIMER", "vct0", vct0, "vct1", vct1);
	con_hex("CNTVCT DELTA", vct_delta);
	if (vct_delta > 0) {
		con_str("TIMER VERDICT", "CNTVCT RUNS PROVEN");
	} else {
		con_str("TIMER VERDICT", "WARNING: TIMER NOT ADVANCING");
	}
	con_skip();

	/* =========================================================================
	 * PHASE 2: FDT Memory, Reserved-Memory, & PSCI Node Probing
	 * ========================================================================= */
	pstore_write("[0B:2] FDT & PSCI PROBE\n");
	con_str("PHASE 2", "FDT & PSCI INTERFACE PROBE");

	struct fdt_psci_info psci_info;
	int psci_smc_valid = 0;

	if (fdt_is_valid(stage0b_boot_info.x0)) {
		con_str("FDT", "VALID FDT MAGIC (0xd00dfeed)");
		fdt_dump_memory(stage0b_boot_info.x0);
		fdt_dump_reserved_mem(stage0b_boot_info.x0);

		if (fdt_get_psci(stage0b_boot_info.x0, &psci_info)) {
			con_str("PSCI COMPAT", psci_info.compatible);
			con_str("PSCI METHOD", psci_info.method);
			if (streq(psci_info.method, "smc")) {
				psci_smc_valid = 1;
			} else {
				con_str("PSCI SKIP", "METHOD NOT SMC (SKIPPING CALLS)");
				con_str("PSCI FOUND", psci_info.method);
				pstore_write("[0B:2] PSCI METHOD NOT SMC - SKIPPED\n");
			}
		} else {
			con_str("PSCI NODE", "NOT FOUND IN FDT (SKIPPING CALLS)");
			pstore_write("[0B:2] PSCI NODE NOT FOUND - SKIPPED\n");
		}

		/* Enumerate CPU nodes from FDT */
		fdt_dump_cpus(stage0b_boot_info.x0);
	} else {
		con_str("FDT", "INVALID FDT AT X0 (SKIPPING CALLS)");
	}

	/* Call PSCI_VERSION only if conduit is exactly "smc" */
	if (psci_smc_valid) {
		int64_t psci_ver = psci_call(PSCI_0_2_FN_PSCI_VERSION, 0, 0, 0);
		con_hex("PSCI_VERSION", (uint64_t)psci_ver);
		if (psci_ver >= 0) {
			uint32_t maj = (uint32_t)((psci_ver >> 16) & 0xffff);
			uint32_t min = (uint32_t)(psci_ver & 0xffff);
			con_hex2("PSCI VER DECODE", "Major", maj, "Minor", min);
		} else {
			con_str("PSCI STATUS", "PSCI_VERSION RETURNED ERROR");
		}
	} else {
		con_str("PSCI_VERSION", "SKIPPED (CONDUIT NOT EXACTLY SMC)");
	}
	con_skip();

	/* Explicit page transition before Phase 3 so Gold Core results are never clipped */
	con_page(2500);

	/* =========================================================================
	 * PHASE 3: Gold Core Bringup via PSCI CPU_ON_64
	 * ========================================================================= */
	pstore_write("[0B:3] WAKING GOLD CORE\n");
	con_str("PHASE 3", "GOLD CORE (reg 0x100) CPU_ON_64");

	struct stage0b_shared *shared = (struct stage0b_shared *)get_shared_struct_pa();
	uint64_t sec_entry = get_secondary_entry_pa();

	/* Clear shared struct in memory */
	uint8_t *p_shared = (uint8_t *)shared;
	for (int i = 0; i < (int)sizeof(*shared); i++)
		p_shared[i] = 0;

	/* Clean shared struct to PoC so secondary reads zeros */
	clean_and_invalidate_range((uintptr_t)shared, (uintptr_t)shared + sizeof(*shared));

	con_hex("SEC ENTRY PA", sec_entry);
	con_hex("SHARED STRUCT PA", (uint64_t)(uintptr_t)shared);

	int64_t cpu_on_ret = -1;
	if (psci_smc_valid) {
		/* Target CPU: reg 0x100 (Aff1=1, Aff0=0, Core 4 in Kryo 260 Gold cluster) */
		uint64_t target_cpu = 0x100;
		cpu_on_ret = psci_call(PSCI_0_2_FN64_CPU_ON, target_cpu, sec_entry, (uint64_t)(uintptr_t)shared);

		con_hex("CPU_ON_64 RET", (uint64_t)cpu_on_ret);
		switch ((int32_t)cpu_on_ret) {
		case 0:
			con_str("PSCI DECODE", "0: PSCI_SUCCESS");
			break;
		case -1:
			con_str("PSCI DECODE", "-1 (0xFFFFFFFFFFFFFFFF): NOT_SUPPORTED");
			break;
		case -2:
			con_str("PSCI DECODE", "-2 (0xFFFFFFFFFFFFFFFE): INVALID_PARAMETERS");
			break;
		case -3:
			con_str("PSCI DECODE", "-3 (0xFFFFFFFFFFFFFFFD): DENIED");
			break;
		case -4:
			con_str("PSCI DECODE", "-4 (0xFFFFFFFFFFFFFFFC): ALREADY_ON (WAITING ANYWAY)");
			break;
		case -5:
			con_str("PSCI DECODE", "-5 (0xFFFFFFFFFFFFFFFB): ON_PENDING");
			break;
		case -6:
			con_str("PSCI DECODE", "-6 (0xFFFFFFFFFFFFFFFA): INTERNAL_FAILURE");
			break;
		default:
			con_str("PSCI DECODE", "OTHER RETURN VALUE");
			break;
		}
	} else {
		con_str("CPU_ON_64", "SKIPPED (CONDUIT NOT EXACTLY SMC)");
	}

	/*
	 * Bounded wait loop based on CNTVCT_EL0:
	 * If CNTFRQ_EL0 was 0, eff_timer_freq defaults to FDT timer clock-frequency (0x124f800 = 19.2MHz).
	 * Wait up to ~3 seconds for the secondary core to write its payload or exception trap.
	 * Even if CPU_ON returned ALREADY_ON (-4), wait for the shared struct anyway!
	 */
	uint64_t timeout_ticks = eff_timer_freq * 3;
	uint64_t wait_start = rsr("CNTVCT_EL0");
	int woke = 0;

	if (psci_smc_valid) {
		while ((rsr("CNTVCT_EL0") - wait_start) < timeout_ticks) {
			/* Invalidate cache line over shared struct to see DRAM update from secondary */
			clean_and_invalidate_range((uintptr_t)shared, (uintptr_t)shared + sizeof(*shared));

			if (shared->magic == STG0B_GOLD_MAGIC || shared->magic == STG0B_EXC_MAGIC) {
				woke = 1;
				break;
			}

			/* Low-power wait for secondary's sev event */
			__asm__ volatile("wfe");
		}
	}

	if (woke && shared->magic == STG0B_GOLD_MAGIC) {
		con_str("GOLD CORE STATUS", "WAKEUP SUCCESS");
		con_hex("GOLD CURRENTEL", shared->current_el);
		con_hex("GOLD MIDR", shared->midr);
		con_hex64("GOLD MPIDR", shared->mpidr);
		con_hex("GOLD SCTLR", shared->sctlr);
		con_hex("GOLD MMFR0", shared->mmfr0);
		con_hex("GOLD MMFR1", shared->mmfr1);
		con_hex("GOLD MMFR2", shared->mmfr2);
		con_hex("GOLD ISAR0", shared->isar0);
		con_hex("GOLD ISAR1", shared->isar1);

		uint32_t gold_tgran16 = (uint32_t)((shared->mmfr0 >> 20) & 0xf);
		con_hex("GOLD TGRAN16", (uint64_t)gold_tgran16);
		if (gold_tgran16 == 1) {
			con_str("TGRAN16 VERDICT", "CONFIRMED: 16KB GRANULE SUPPORTED ON GOLD CORE!");
		} else {
			con_str("TGRAN16 VERDICT", "CONFIRMED: 16KB GRANULE NOT SUPPORTED ON GOLD CORE");
		}
	} else if (woke && shared->magic == STG0B_EXC_MAGIC) {
		con_str("GOLD CORE STATUS", "SECONDARY TRAPPED IN EXCEPTION");
		con_hex("SEC EXC SLOT", shared->exc_slot);
		con_hex("SEC ESR", shared->exc_esr);
		con_hex("SEC FAR", shared->exc_far);
		con_hex("SEC ELR", shared->exc_elr);
	} else {
		con_str("GOLD CORE STATUS", "TIMEOUT: GOLD CORE FAILED TO ARRIVE");
		con_hex("CPU_ON RET", (uint64_t)cpu_on_ret);
	}
	con_skip();

	con_str("STAGE 0B", "COMPLETE - CAPTURE PHOTO - HOLD POWER TO REBOOT");
	pstore_write("=== STAGE 0B DONE ===\n");

	/* Final full-framebuffer flush to PoC */
	con_flush_fb();

	/* Park primary core in wfe loop */
	for (;;) {
		__asm__ volatile("wfe");
	}
}
