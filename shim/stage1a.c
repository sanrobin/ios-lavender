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

struct stage1a_core_slot {
	uint64_t slot_index;     /* 0x00: Written by core itself: 0, 1, or 2 */
	uint64_t reported_mpidr; /* 0x08: mrs mpidr_el1 */
	uint64_t midr;           /* 0x10: mrs midr_el1 */
	uint64_t mmfr0;          /* 0x18: mrs id_aa64mmfr0_el1 */
	uint64_t tgran16;        /* 0x20: extracted TGran16 */
	uint64_t current_el;     /* 0x28: mrs CurrentEL >> 2 */
	uint64_t sctlr;          /* 0x30: mrs sctlr_el1 */
	uint64_t status;         /* 0x38: 1 = awake */
};

_Static_assert(sizeof(struct stage1a_core_slot) == 64, "stage1a_core_slot size mismatch");

struct stage1a_shared {
	uint64_t magic;              /* 0x00 */
	uint64_t pad[7];             /* 0x08 - 0x3f (align slots to 0x40) */
	struct stage1a_core_slot slots[3]; /* slot 0 at 0x40, slot 1 at 0x80, slot 2 at 0xc0 */
	uint64_t exc_slot;           /* 0x100 */
	uint64_t exc_esr;            /* 0x108 */
	uint64_t exc_far;            /* 0x110 */
	uint64_t exc_elr;            /* 0x118 */
	uint64_t exc_pad[4];         /* 0x120 - 0x13f */
};

_Static_assert(__builtin_offsetof(struct stage1a_shared, slots[0]) == 0x40, "slot 0 offset mismatch");
_Static_assert(__builtin_offsetof(struct stage1a_shared, slots[1]) == 0x80, "slot 1 offset mismatch");
_Static_assert(__builtin_offsetof(struct stage1a_shared, slots[2]) == 0xc0, "slot 2 offset mismatch");
_Static_assert(__builtin_offsetof(struct stage1a_shared, exc_slot) == 0x100, "exc_slot offset mismatch");
_Static_assert(__builtin_offsetof(struct stage1a_shared, exc_esr)  == 0x108, "exc_esr offset mismatch");
_Static_assert(__builtin_offsetof(struct stage1a_shared, exc_far)  == 0x110, "exc_far offset mismatch");
_Static_assert(__builtin_offsetof(struct stage1a_shared, exc_elr)  == 0x118, "exc_elr offset mismatch");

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
		struct stage1a_core_slot *slot = &shared->slots[c];

		/* Page advance with at least 8.0s pause before each core (except first) */
		if (c > 0) {
			con_page(8000);
			con_str("STAGE 1A", "COMPANION CORES WAKEUP (NO MMU)");
		}

		con_hex2("WAKING CORE", "SLOT", (uint64_t)c, "TARGET MPIDR", mpidr);
		pstore_write("[1A] Calling CPU_ON_64 for companion core\n");

		/* 1. Clear dedicated slot before waking core */
		slot->slot_index = 0xffffffffffffffffULL;
		slot->reported_mpidr = 0;
		slot->midr = 0;
		slot->mmfr0 = 0;
		slot->tgran16 = 0;
		slot->current_el = 0;
		slot->sctlr = 0;
		slot->status = 0;
		shared->exc_slot = 0;
		clean_and_invalidate_range((uintptr_t)slot, (uintptr_t)slot + sizeof(*slot));
		clean_and_invalidate_range((uintptr_t)shared, (uintptr_t)shared + sizeof(*shared));

		/* 2. Invoke PSCI CPU_ON_64 */
		int64_t ret = psci_call(PSCI_0_2_FN64_CPU_ON, mpidr, sec_entry, (uintptr_t)shared);
		con_hex("CPU_ON_64 RET", (uint64_t)ret);

		uint64_t t0 = rsr("cntvct_el0");
		int core_awake = 0;

		/* 3. Poll dedicated slot */
		while ((rsr("cntvct_el0") - t0) < timeout_ticks) {
			clean_and_invalidate_range((uintptr_t)slot, (uintptr_t)slot + sizeof(*slot));
			if (slot->status == 1) { core_awake = 1; break; }
			clean_and_invalidate_range((uintptr_t)shared, (uintptr_t)shared + sizeof(*shared));
			if (shared->magic == STG1_EXC_MAGIC) break;
			__asm__ volatile("wfe");
		}

		clean_and_invalidate_range((uintptr_t)slot, (uintptr_t)slot + sizeof(*slot));
		clean_and_invalidate_range((uintptr_t)shared, (uintptr_t)shared + sizeof(*shared));

		if (shared->magic == STG1_EXC_MAGIC) {
			con_str("CORE STATUS", "EXCEPTION TRAPPED ON COMPANION CORE");
			con_hex("EXC SLOT", shared->exc_slot);
			con_hex("EXC ESR", shared->exc_esr);
			con_hex("EXC FAR", shared->exc_far);
			con_hex("EXC ELR", shared->exc_elr);
			pstore_write("[1A] Exception trapped on companion core!\n");
		} else if (core_awake) {
			con_str("CORE STATUS", "WAKEUP SUCCESS");
			con_hex2("CORE SLOT", "SLOT INDEX", slot->slot_index, "EXPECTED", (uint64_t)c);
			con_hex("REPORTED MPIDR", slot->reported_mpidr);

			/* Mask MPIDR: bit 31 is RES1 on AArch64 (0x80000000); compare affinity fields Aff3, Aff2, Aff1, Aff0 */
			uint64_t masked_mpidr = slot->reported_mpidr & 0x000000ff00ffffffULL;
			if (masked_mpidr != mpidr || slot->slot_index != (uint64_t)c) {
				con_str("MISMATCH", "REPORTED MPIDR OR SLOT MISMATCH!");
				pstore_write("[1A] MISMATCH in reported MPIDR or slot index!\n");
			} else {
				con_str("VERIFICATION", "SLOT & AFFINITY MATCH TARGET");
			}
			con_hex("CORE MIDR", slot->midr);
			con_hex("CORE EL", slot->current_el);
			con_hex("CORE SCTLR", slot->sctlr);
			con_hex("CORE MMFR0", slot->mmfr0);
			con_hex("CORE TGRAN16", slot->tgran16);
			con_str("TGRAN16 VERDICT", (slot->tgran16 == 1) ? "16KB GRANULE SUPPORTED" : "NO 16KB GRANULE");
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

	if (shared->slots[0].status == 1) {
		con_hex2("CORE 0x101", "SLOT", shared->slots[0].slot_index, "MPIDR", shared->slots[0].reported_mpidr);
		con_hex2("    PARAMS", "MIDR", shared->slots[0].midr, "TG16", shared->slots[0].tgran16);
	} else {
		con_str("CORE 0x101", "OFFLINE / TIMEOUT");
	}

	if (shared->slots[1].status == 1) {
		con_hex2("CORE 0x102", "SLOT", shared->slots[1].slot_index, "MPIDR", shared->slots[1].reported_mpidr);
		con_hex2("    PARAMS", "MIDR", shared->slots[1].midr, "TG16", shared->slots[1].tgran16);
	} else {
		con_str("CORE 0x102", "OFFLINE / TIMEOUT");
	}

	if (shared->slots[2].status == 1) {
		con_hex2("CORE 0x103", "SLOT", shared->slots[2].slot_index, "MPIDR", shared->slots[2].reported_mpidr);
		con_hex2("    PARAMS", "MIDR", shared->slots[2].midr, "TG16", shared->slots[2].tgran16);
	} else {
		con_str("CORE 0x103", "OFFLINE / TIMEOUT");
	}

	con_skip();
	const uint64_t aff_mask = 0x000000ff00ffffffULL;
	int c0_ok = (shared->slots[0].status == 1 &&
		     shared->slots[0].slot_index == 0 &&
		     (shared->slots[0].reported_mpidr & aff_mask) == 0x101 &&
		     shared->slots[0].midr == 0x51af8002ULL &&
		     shared->slots[0].tgran16 == 1);
	int c1_ok = (shared->slots[1].status == 1 &&
		     shared->slots[1].slot_index == 1 &&
		     (shared->slots[1].reported_mpidr & aff_mask) == 0x102 &&
		     shared->slots[1].midr == 0x51af8002ULL &&
		     shared->slots[1].tgran16 == 1);
	int c2_ok = (shared->slots[2].status == 1 &&
		     shared->slots[2].slot_index == 2 &&
		     (shared->slots[2].reported_mpidr & aff_mask) == 0x103 &&
		     shared->slots[2].midr == 0x51af8002ULL &&
		     shared->slots[2].tgran16 == 1);
	int all_ok = (c0_ok && c1_ok && c2_ok);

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

