/*
 * Stage 1 Bare-Metal Diagnostic & MMU Test for Xiaomi Redmi Note 7 (lavender)
 *
 * Safety & Architecture Rules:
 * 1. Executes strictly at EL1.
 * 2. Primary core (Silver Core 0) probes PSCI conduit (SMC only) and wakes Gold core 0x100.
 * 3. Gold Core 0x100 builds 16 KB-granule page tables identity-mapping ONLY:
 *    - Shim image, stacks, and shared struct (0x80080000 - 0x800C0000, Normal WB Inner Shareable)
 *    - Continuous splash framebuffer (0x9D400000 - 0x9F700000, Normal Non-Cacheable)
 *    - Persistent ramoops pstore (0xA0000000 - 0xA03FFFFF, Device-nGnRnE)
 *    - Everything else is strictly UNMAPPED (fault descriptor) to protect against speculative XPU traps.
 * 4. Enables MMU (caches justified with clean/invalidate to PoC), verifies identity execution,
 *    records success into shared struct, disables MMU, and parks.
 * 5. Primary core wakes Cores 0x101, 0x102, and 0x103 one at a time via PSCI CPU_ON_64,
 *    recording MIDR and TGran16 with bounded timeouts.
 * 6. Secondary core exception vectors record ESR/FAR/ELR into shared struct and park (NO console calls).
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

extern struct boot_info stage1_boot_info;

/* Magic signatures */
#define STG1_GLD0_MAGIC		0x53544731474C4430ULL	/* "STG1GLD0" */
#define STG1_MMU_MAGIC		0x535447314D4D5531ULL	/* "STG1MMU1" */
#define STG1_DONE_MAGIC		0x53544731444F4E45ULL	/* "STG1DONE" */
#define STG1_EXC_MAGIC		0x5354473142455843ULL	/* "STG1EXC" */

struct stage1_shared {
	uint64_t magic;
	uint64_t current_el;
	uint64_t midr;
	uint64_t mpidr;
	uint64_t sctlr_before;
	uint64_t mmfr0;
	uint64_t sctlr_after_mmu;
	uint64_t mmu_test_result;
	uint64_t core101_midr;
	uint64_t core101_mmfr0;
	uint64_t core101_status;
	uint64_t core102_midr;
	uint64_t core102_mmfr0;
	uint64_t core102_status;
	uint64_t core103_midr;
	uint64_t core103_mmfr0;
	uint64_t core103_status;
	uint64_t exc_slot;
	uint64_t exc_esr;
	uint64_t exc_far;
	uint64_t exc_elr;
	uint64_t reserved;
};

extern struct stage1_shared stage1_shared;
extern uint64_t get_stage1_secondary_entry_pa(void);
extern uint64_t get_stage1_shared_pa(void);

extern char _head[], _end[];

#define rsr(r) ({ uint64_t _v; __asm__ volatile("mrs %0, " r : "=r"(_v)); _v; })
#define wsr(r, v) __asm__ volatile("msr " r ", %0" : : "r"((uint64_t)(v)))

/* PSCI Definitions */
#define PSCI_0_2_FN_PSCI_VERSION	0x84000000U
#define PSCI_0_2_FN64_CPU_ON		0xc4000003U

/* 16 KB Granule Translation Table Constants */
#define PG_SHIFT	14
#define PG_SIZE		(1UL << PG_SHIFT)		/* 16 KB */
#define BLK_SHIFT	25
#define BLK_SIZE	(1UL << BLK_SHIFT)		/* 32 MB level-2 block */
#define NENT		2048				/* 2048 entries per 16 KB table */

#define ATTR_DEV	0	/* MAIR attr0 = 0x00 Device-nGnRnE */
#define ATTR_WB		1	/* MAIR attr1 = 0xFF Normal WB Inner/Outer Read/Write-Alloc */
#define ATTR_NC		2	/* MAIR attr2 = 0x44 Normal Non-Cacheable (write-combining) */
#define MAIR_VAL	0x44ff00UL

#define D_BLOCK		1UL
#define D_TABLE		3UL
#define D_PAGE		3UL
#define D_ATTR(i)	((uint64_t)(i) << 2)
#define D_SH_OUTER	(2UL << 8)
#define D_SH_INNER	(3UL << 8)
#define D_AF		(1UL << 10)
#define D_PXN		(1UL << 53)
#define D_UXN		(1UL << 54)

#define DEV_FLAGS	(D_ATTR(ATTR_DEV) | D_AF | D_PXN | D_UXN)
#define WB_FLAGS	(D_ATTR(ATTR_WB) | D_SH_INNER | D_AF | D_UXN)
#define NC_FLAGS	(D_ATTR(ATTR_NC) | D_SH_OUTER | D_AF | D_PXN | D_UXN)

/*
 * TCR_EL1:
 * - T0SZ=28 (36-bit VA, walk starts at Level 2, 64 GB space)
 * - IRGN0=0b01 (Normal WB Inner)
 * - ORGN0=0b01 (Normal WB Outer)
 * - SH0=0b11 (Inner Shareable)
 * - TG0=0b10 (16 KB translation granule for TTBR0)
 * - T1SZ=28, EPD1=1 (TTBR1 disabled)
 * - TG1=0b01 (16 KB)
 * - IPS=0b010 (40-bit Physical Address space, matching ID_AA64MMFR0 PARange=2)
 */
#define TCR_VAL		(28UL | (1UL << 8) | (1UL << 10) | (3UL << 12) | (2UL << 14) | \
			 (28UL << 16) | (1UL << 23) | (1UL << 30) | (2UL << 32))

#define SCTLR_M		(1UL << 0)
#define SCTLR_A		(1UL << 1)
#define SCTLR_C		(1UL << 2)
#define SCTLR_I		(1UL << 12)
#define SCTLR_WXN	(1UL << 19)

/* 5 tables of 16 KB: 1 L2 table + 4 L3 tables = 80 KB total */
#define NUM_TABLES	5
static uint64_t pt_pool[NUM_TABLES * NENT] __attribute__((aligned(16384)));

static void zero_table(uint64_t *t)
{
	for (int i = 0; i < NENT; i++)
		t[i] = 0;
}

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

/*
 * Gold Core MMU Test Routine:
 * Executed by Gold Core 0x100 after waking up via PSCI CPU_ON_64.
 */
void gold_core_mmu_test(struct stage1_shared *shared)
{
	shared->current_el = (rsr("CurrentEL") >> 2) & 3;
	shared->midr = rsr("midr_el1");
	shared->mpidr = rsr("mpidr_el1");
	shared->mmfr0 = rsr("id_aa64mmfr0_el1");
	uint64_t sctlr_init = rsr("sctlr_el1");
	shared->sctlr_before = sctlr_init;
	shared->magic = STG1_GLD0_MAGIC;
	shared->mmu_test_result = 0;

	/* 1. Build identity-mapped 16 KB-granule page tables */
	uint64_t *l2 = &pt_pool[0 * NENT];
	uint64_t *l3_img = &pt_pool[1 * NENT];
	uint64_t *l3_fb1 = &pt_pool[2 * NENT];
	uint64_t *l3_fb2 = &pt_pool[3 * NENT];
	uint64_t *l3_pst = &pt_pool[4 * NENT];

	zero_table(l2);
	zero_table(l3_img);
	zero_table(l3_fb1);
	zero_table(l3_fb2);
	zero_table(l3_pst);

	/*
	 * Region 1: Shim image and stacks (around 0x80080000 - 0x800C0000)
	 * Block 64 (0x80000000 - 0x81FFFFFF)
	 */
	uintptr_t img_lo = (uintptr_t)_head & ~(PG_SIZE - 1);
	uintptr_t img_hi = ((uintptr_t)_end + PG_SIZE - 1) & ~(PG_SIZE - 1);
	uint64_t blk64_base = 64ULL << BLK_SHIFT;

	for (int i = 0; i < NENT; i++) {
		uint64_t pa = blk64_base + ((uint64_t)i << PG_SHIFT);
		if (pa >= img_lo && pa < img_hi) {
			l3_img[i] = pa | WB_FLAGS | D_PAGE;
		}
	}
	l2[64] = (uintptr_t)l3_img | D_TABLE;

	/*
	 * Region 2: Continuous splash framebuffer (0x9D400000 - 0x9F700000, 35 MB)
	 * Spans Block 78 (0x9C000000 - 0x9DFFFFFF) and Block 79 (0x9E000000 - 0x9FFFFFFF)
	 * Mapped as Normal Non-Cacheable (NC_FLAGS) to ensure display hardware coherence
	 */
	uint64_t blk78_base = 78ULL << BLK_SHIFT;
	for (int i = 0; i < NENT; i++) {
		uint64_t pa = blk78_base + ((uint64_t)i << PG_SHIFT);
		if (pa >= 0x9d400000ULL && pa <= 0x9dffffffULL) {
			l3_fb1[i] = pa | NC_FLAGS | D_PAGE;
		}
	}
	l2[78] = (uintptr_t)l3_fb1 | D_TABLE;

	uint64_t blk79_base = 79ULL << BLK_SHIFT;
	for (int i = 0; i < NENT; i++) {
		uint64_t pa = blk79_base + ((uint64_t)i << PG_SHIFT);
		if (pa >= 0x9e000000ULL && pa < 0x9f700000ULL) {
			l3_fb2[i] = pa | NC_FLAGS | D_PAGE;
		}
	}
	l2[79] = (uintptr_t)l3_fb2 | D_TABLE;

	/*
	 * Region 3: Persistent ramoops pstore (0xA0000000 - 0xA03FFFFF, 4 MB)
	 * Sits in Block 80 (0xA0000000 - 0xA1FFFFFF)
	 * Mapped as Device-nGnRnE (DEV_FLAGS) to guarantee ordered unbuffered writes
	 */
	uint64_t blk80_base = 80ULL << BLK_SHIFT;
	for (int i = 0; i < NENT; i++) {
		uint64_t pa = blk80_base + ((uint64_t)i << PG_SHIFT);
		if (pa >= 0xa0000000ULL && pa < 0xa0400000ULL) {
			l3_pst[i] = pa | DEV_FLAGS | D_PAGE;
		}
	}
	l2[80] = (uintptr_t)l3_pst | D_TABLE;

	/* All other L2 entries remain 0 (strictly unmapped / fault) */

	/* 2. Flush page tables to Point of Coherency (PoC) */
	clean_and_invalidate_range((uintptr_t)pt_pool, (uintptr_t)pt_pool + sizeof(pt_pool));

	/* Invalidate I-cache and ensure clean D-cache for our image */
	clean_and_invalidate_range(img_lo, img_hi);
	__asm__ volatile("ic iallu; dsb sy; isb" ::: "memory");

	/* 3. Install MAIR, TCR, and TTBR0 */
	wsr("mair_el1", MAIR_VAL);
	wsr("tcr_el1", TCR_VAL);
	wsr("ttbr0_el1", (uintptr_t)l2);
	__asm__ volatile("isb; tlbi vmalle1; dsb sy; isb" ::: "memory");

	/* 4. Enable MMU and Caches */
	uint64_t sctlr = sctlr_init;
	sctlr &= ~(SCTLR_A | SCTLR_WXN);
	sctlr |= SCTLR_M | SCTLR_I | SCTLR_C;
	wsr("sctlr_el1", sctlr);
	__asm__ volatile("isb" ::: "memory");

	/* 5. Short test routine under active MMU */
	uint64_t sctlr_active = rsr("sctlr_el1");
	shared->sctlr_after_mmu = sctlr_active;

	/* Write MMU success magic through translation */
	shared->mmu_test_result = 1;
	shared->magic = STG1_MMU_MAGIC;

	/* 6. Clean shared struct to PoC before turning MMU off */
	clean_and_invalidate_range((uintptr_t)shared, (uintptr_t)shared + sizeof(*shared));

	/* 7. Turn MMU off to park in clean architectural state */
	sctlr &= ~(SCTLR_M | SCTLR_C | SCTLR_I);
	wsr("sctlr_el1", sctlr);
	__asm__ volatile("isb; tlbi vmalle1; dsb sy; isb" ::: "memory");

	/* Mark completion */
	shared->magic = STG1_DONE_MAGIC;
}

void exc_handler(int slot, uint64_t *regs)
{
	(void)regs;
	uint64_t el = (rsr("CurrentEL") >> 2) & 3;
	con_clear(0x00800000U);
	con_str("PANIC", "UNEXPECTED TRAP IN STAGE 1 PRIMARY");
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

void stage1_main(uintptr_t dtb_from_abl)
{
	(void)dtb_from_abl;

	/* 1. Initialize persistent ramoops log channel */
	pstore_init();
	pstore_write("=== LAVENDER STAGE 1 START ===\n");

	/* 2. Initialize console */
	con_init(4);
	con_clear(DARK_BG);
	con_draw_test_pattern();

	con_str("STAGE 1", "GOLD CORE MMU & MULTI-CORE TEST");
	con_str("PHASE", "16KB GRANULE IDENTITY MMU TEST");
	con_skip();

	/* =========================================================================
	 * PHASE 1: Gold Core 0x100 Wakeup & 16 KB Granule MMU Test
	 * ========================================================================= */
	pstore_write("[1:1] GOLD CORE 0x100 MMU TEST\n");
	con_str("PHASE 1", "GOLD CORE 0x100 MMU TEST");

	struct stage1_shared *shared = (struct stage1_shared *)get_stage1_shared_pa();
	uint64_t sec_entry = get_stage1_secondary_entry_pa();

	/* Verify PSCI conduit is smc */
	struct fdt_psci_info psci_info;
	int psci_smc_valid = 0;
	if (fdt_is_valid(stage1_boot_info.x0)) {
		if (fdt_get_psci(stage1_boot_info.x0, &psci_info) && streq(psci_info.method, "smc")) {
			psci_smc_valid = 1;
		}
	}

	if (!psci_smc_valid) {
		con_str("PSCI ERROR", "CONDUIT NOT SMC (ABORTING)");
		pstore_write("[1:1] ABORT: PSCI conduit not SMC\n");
		for (;;) __asm__ volatile("wfe");
	}

	/* Initialize shared struct */
	shared->magic = 0;
	shared->mmu_test_result = 0;
	shared->exc_slot = 0;
	clean_and_invalidate_range((uintptr_t)shared, (uintptr_t)shared + sizeof(*shared));

	con_hex("SEC ENTRY PA", sec_entry);
	con_hex("SHARED STRUCT PA", (uintptr_t)shared);

	int64_t ret = psci_call(PSCI_0_2_FN64_CPU_ON, 0x100, sec_entry, (uintptr_t)shared);
	con_hex("CPU_ON_64 RET", (uint64_t)ret);

	/* Bounded wait for Gold Core MMU test (3 seconds) */
	uint64_t freq = rsr("cntfrq_el0");
	if (freq == 0) freq = 19200000ULL;
	uint64_t timeout_ticks = freq * 3;
	uint64_t t_start = rsr("cntvct_el0");
	int success = 0;

	while ((rsr("cntvct_el0") - t_start) < timeout_ticks) {
		clean_and_invalidate_range((uintptr_t)shared, (uintptr_t)shared + 64);
		if (shared->magic == STG1_DONE_MAGIC) {
			success = 1;
			break;
		}
		if (shared->magic == STG1_EXC_MAGIC) {
			break;
		}
		__asm__ volatile("wfe");
	}

	clean_and_invalidate_range((uintptr_t)shared, (uintptr_t)shared + sizeof(*shared));

	if (shared->magic == STG1_EXC_MAGIC) {
		con_str("GOLD STATUS", "EXCEPTION TRAPPED ON GOLD CORE");
		con_hex("EXC SLOT", shared->exc_slot);
		con_hex("EXC ESR", shared->exc_esr);
		con_hex("EXC FAR", shared->exc_far);
		con_hex("EXC ELR", shared->exc_elr);
		pstore_write("[1:1] Secondary Core Trapped Exception!\n");
	} else if (success) {
		con_str("GOLD STATUS", "MMU TEST SUCCESSFUL");
		con_hex("GOLD CURRENTEL", shared->current_el);
		con_hex("GOLD MIDR", shared->midr);
		con_hex("GOLD MPIDR", shared->mpidr);
		con_hex("SCTLR BEFORE", shared->sctlr_before);
		con_hex("SCTLR ACTIVE MMU", shared->sctlr_after_mmu);
		con_hex("MMU TEST RESULT", shared->mmu_test_result);
		con_str("MMU VERDICT", "16KB GRANULE IDENTITY MMU PROVEN!");
		pstore_write("[1:1] 16KB Granule MMU Test Passed on Gold Core 0x100!\n");
	} else {
		con_str("GOLD STATUS", "TIMEOUT WAITING FOR GOLD CORE MMU");
		pstore_write("[1:1] Timeout waiting for Gold Core 0x100 MMU test\n");
	}
	con_skip();

	/* Explicit page pause before Phase 2 */
	con_page(2500);

	/* =========================================================================
	 * PHASE 2: Multi-Core Bringup (Cores 0x101, 0x102, 0x103)
	 * ========================================================================= */
	pstore_write("[1:2] MULTI-CORE BRINGUP (0x101..0x103)\n");
	con_str("PHASE 2", "WAKING REMAINING GOLD CORES");

	uint64_t target_cores[3] = { 0x101, 0x102, 0x103 };

	for (int c = 0; c < 3; c++) {
		uint64_t mpidr = target_cores[c];
		con_hex("WAKING CORE", mpidr);

		if (c == 0) shared->core101_status = 0;
		if (c == 1) shared->core102_status = 0;
		if (c == 2) shared->core103_status = 0;
		clean_and_invalidate_range((uintptr_t)shared, (uintptr_t)shared + sizeof(*shared));

		int64_t r = psci_call(PSCI_0_2_FN64_CPU_ON, mpidr, sec_entry, (uintptr_t)shared);
		con_hex("CPU_ON_64 RET", (uint64_t)r);

		uint64_t t0 = rsr("cntvct_el0");
		int core_awake = 0;
		while ((rsr("cntvct_el0") - t0) < timeout_ticks) {
			clean_and_invalidate_range((uintptr_t)shared, (uintptr_t)shared + sizeof(*shared));
			if (c == 0 && shared->core101_status == 1) { core_awake = 1; break; }
			if (c == 1 && shared->core102_status == 1) { core_awake = 1; break; }
			if (c == 2 && shared->core103_status == 1) { core_awake = 1; break; }
			__asm__ volatile("wfe");
		}

		clean_and_invalidate_range((uintptr_t)shared, (uintptr_t)shared + sizeof(*shared));
		if (core_awake) {
			uint64_t midr = (c == 0) ? shared->core101_midr : (c == 1) ? shared->core102_midr : shared->core103_midr;
			uint64_t mmfr0 = (c == 0) ? shared->core101_mmfr0 : (c == 1) ? shared->core102_mmfr0 : shared->core103_mmfr0;
			uint64_t tgran16 = (mmfr0 >> 20) & 0xf;

			con_hex("CORE MIDR", midr);
			con_hex("CORE TGRAN16", tgran16);
			con_str("CORE STATUS", (tgran16 == 1) ? "ONLINE (16KB OK)" : "ONLINE (NO 16KB)");
		} else {
			con_str("CORE STATUS", "TIMEOUT (OFFLINE)");
		}
		con_skip();
	}

	con_str("STAGE 1", "COMPLETE - CAPTURE PHOTO - HOLD POWER TO REBOOT");
	pstore_write("=== STAGE 1 DONE ===\n");
	con_flush_fb();

	for (;;) {
		__asm__ volatile("wfe");
	}
}
