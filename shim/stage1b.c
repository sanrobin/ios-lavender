/*
 * Stage 1b Bare-Metal Gold Core 16 KB Granule MMU Diagnostic for lavender
 *
 * Focus:
 * 1. TGran16 Hardware Gate:
 *    - Gold core 0x100 reads ID_AA64MMFR0_EL1.
 *    - If TGran16 == 0, aborts immediately with STAGE_1B_ABORT_NO_TG16 marker.
 * 2. 16 KB Granule Identity Page Tables:
 *    - Root Level 2 table (2048 entries, 32 MB per entry) starting at 36-bit VA.
 *    - L3 Page tables (16 KB pages, 2048 entries each):
 *        Region 1: Shim image & stacks (0x80080000 - 0x800C0000) -> WB_FLAGS
 *        Region 2: Splash Framebuffer (0x9D400000 - 0x9F700000) -> NC_FLAGS
 *        Region 3: Persistent Ramoops Pstore (0xA0000000 - 0xA0400000) -> DEV_FLAGS
 *        All other ranges: strictly unmapped (translation fault).
 * 3. Stepwise Stage Progression & Register Read-backs:
 *    - Step A: Tables built and cleaned to PoC -> STAGE_1B_TABLES_BUILT
 *    - Step B: Registers programmed and read back into shared struct -> STAGE_1B_REGS_SET
 *    - Step C: MMU enabled (SCTLR = 0x00C01805, I=1, C=1, M=1), test write -> STAGE_1B_MMU_ON
 *    - Step D: MMU disabled (SCTLR = 0x00C00800) -> STAGE_1B_MMU_OFF
 *    - Step E: Done -> STAGE_1B_DONE
 * 4. Paging: At least 8-second visual pauses; final summary page stays on screen indefinitely.
 */
#include <stdint.h>
#include "console.h"
#include "fdt.h"

struct stage1b_boot_info {
	uint64_t entry_pc;
	uint64_t x0;
	uint64_t x1;
	uint64_t x2;
	uint64_t x3;
};

extern struct stage1b_boot_info stage1b_boot_info;

/* Stage Markers */
#define STAGE_1B_INIT			0x3142494E4954ULL	/* "1BINIT" */
#define STAGE_1B_ABORT_NO_TG16		0x31424E4F3136ULL	/* "1BNO16" */
#define STAGE_1B_TABLES_BUILT		0x314254424C53ULL	/* "1BTBLS" */
#define STAGE_1B_REGS_SET		0x314252454753ULL	/* "1BREGS" */
#define STAGE_1B_DONE			0x3142444F4E45ULL	/* "1BDONE" */
#define STAGE_1B_EXC			0x5354473145584350ULL	/* "STG1EXCP" */

struct stage1b_shared {
	uint64_t stage_marker;    /* 0x00 */
	uint64_t current_el;      /* 0x08 */
	uint64_t midr;            /* 0x10 */
	uint64_t mpidr;           /* 0x18 */
	uint64_t sctlr_before;    /* 0x20 */
	uint64_t mmfr0;           /* 0x28 */
	uint64_t tgran16;         /* 0x30 */
	uint64_t mair_readback;   /* 0x38 */
	uint64_t tcr_readback;    /* 0x40 */
	uint64_t ttbr0_readback;  /* 0x48 */
	uint64_t sctlr_after_mmu; /* 0x50 */
	uint64_t mmu_test_result; /* 0x58 */
	uint64_t exc_slot;        /* 0x60 */
	uint64_t exc_esr;         /* 0x68 */
	uint64_t exc_far;         /* 0x70 */
	uint64_t exc_elr;         /* 0x78 */
};

_Static_assert(__builtin_offsetof(struct stage1b_shared, stage_marker)    == 0x00, "stage_marker offset mismatch");
_Static_assert(__builtin_offsetof(struct stage1b_shared, current_el)      == 0x08, "current_el offset mismatch");
_Static_assert(__builtin_offsetof(struct stage1b_shared, midr)            == 0x10, "midr offset mismatch");
_Static_assert(__builtin_offsetof(struct stage1b_shared, mpidr)           == 0x18, "mpidr offset mismatch");
_Static_assert(__builtin_offsetof(struct stage1b_shared, sctlr_before)    == 0x20, "sctlr_before offset mismatch");
_Static_assert(__builtin_offsetof(struct stage1b_shared, mmfr0)           == 0x28, "mmfr0 offset mismatch");
_Static_assert(__builtin_offsetof(struct stage1b_shared, tgran16)         == 0x30, "tgran16 offset mismatch");
_Static_assert(__builtin_offsetof(struct stage1b_shared, mair_readback)   == 0x38, "mair_readback offset mismatch");
_Static_assert(__builtin_offsetof(struct stage1b_shared, tcr_readback)    == 0x40, "tcr_readback offset mismatch");
_Static_assert(__builtin_offsetof(struct stage1b_shared, ttbr0_readback)  == 0x48, "ttbr0_readback offset mismatch");
_Static_assert(__builtin_offsetof(struct stage1b_shared, sctlr_after_mmu) == 0x50, "sctlr_after_mmu offset mismatch");
_Static_assert(__builtin_offsetof(struct stage1b_shared, mmu_test_result) == 0x58, "mmu_test_result offset mismatch");
_Static_assert(__builtin_offsetof(struct stage1b_shared, exc_slot)        == 0x60, "exc_slot offset mismatch");
_Static_assert(__builtin_offsetof(struct stage1b_shared, exc_esr)         == 0x68, "exc_esr offset mismatch");
_Static_assert(__builtin_offsetof(struct stage1b_shared, exc_far)         == 0x70, "exc_far offset mismatch");
_Static_assert(__builtin_offsetof(struct stage1b_shared, exc_elr)         == 0x78, "exc_elr offset mismatch");
_Static_assert(sizeof(struct stage1b_shared) == 0x80, "stage1b_shared size mismatch");

extern struct stage1b_shared stage1b_shared;
extern uint64_t get_stage1b_secondary_entry_pa(void);
extern uint64_t get_stage1b_shared_pa(void);
extern void gold_mmu_enable_and_park(struct stage1b_shared *shared) __attribute__((noreturn));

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

#define D_BLOCK		1UL
#define D_TABLE		3UL
#define D_PAGE		3UL

#define ATTR_DEV	0UL	/* MAIR attr0 = 0x00 Device-nGnRnE */
#define ATTR_WB		1UL	/* MAIR attr1 = 0xFF Normal WB Inner/Outer Read/Write-Alloc */
#define ATTR_NC		2UL	/* MAIR attr2 = 0x44 Normal Non-Cacheable (write-combining) */
#define MAIR_VAL	0x000000000044ff00ULL

#define D_ATTR(i)	(((uint64_t)(i) & 7UL) << 2)
#define D_SH_OUTER	(2UL << 8)
#define D_SH_INNER	(3UL << 8)
#define D_AF		(1UL << 10)
#define D_PXN		(1ULL << 53)
#define D_UXN		(1ULL << 54)

#define WB_FLAGS	(D_ATTR(ATTR_WB) | D_SH_INNER | D_AF | D_UXN)
#define NC_FLAGS	(D_ATTR(ATTR_NC) | D_SH_OUTER | D_AF | D_PXN | D_UXN)
#define DEV_FLAGS	(D_ATTR(ATTR_DEV) | D_AF | D_PXN | D_UXN)

_Static_assert(WB_FLAGS == ((1ULL << 2) | (3ULL << 8) | (1ULL << 10) | (1ULL << 54)), "WB_FLAGS mismatch");
_Static_assert(NC_FLAGS == ((2ULL << 2) | (2ULL << 8) | (1ULL << 10) | (1ULL << 53) | (1ULL << 54)), "NC_FLAGS mismatch");
_Static_assert(DEV_FLAGS == ((0ULL << 2) | (1ULL << 10) | (1ULL << 53) | (1ULL << 54)), "DEV_FLAGS mismatch");

/*
 * Named TCR_EL1 Field Macros & Encodings
 */
#define TCR_T0SZ_SHIFT    0
#define TCR_T0SZ(v)       (((uint64_t)(v) & 0x3fULL) << TCR_T0SZ_SHIFT)

#define TCR_EPD0_SHIFT    7
#define TCR_EPD0(v)       (((uint64_t)(v) & 1ULL) << TCR_EPD0_SHIFT)

#define TCR_IRGN0_SHIFT   8
#define TCR_IRGN0(v)      (((uint64_t)(v) & 3ULL) << TCR_IRGN0_SHIFT)

#define TCR_ORGN0_SHIFT   10
#define TCR_ORGN0(v)      (((uint64_t)(v) & 3ULL) << TCR_ORGN0_SHIFT)

#define TCR_SH0_SHIFT     12
#define TCR_SH0(v)        (((uint64_t)(v) & 3ULL) << TCR_SH0_SHIFT)

#define TCR_TG0_SHIFT     14
#define TCR_TG0(v)        (((uint64_t)(v) & 3ULL) << TCR_TG0_SHIFT)

#define TCR_T1SZ_SHIFT    16
#define TCR_T1SZ(v)       (((uint64_t)(v) & 0x3fULL) << TCR_T1SZ_SHIFT)

#define TCR_A1_SHIFT      22
#define TCR_A1(v)         (((uint64_t)(v) & 1ULL) << TCR_A1_SHIFT)

#define TCR_EPD1_SHIFT    23
#define TCR_EPD1(v)       (((uint64_t)(v) & 1ULL) << TCR_EPD1_SHIFT)

#define TCR_IRGN1_SHIFT   24
#define TCR_IRGN1(v)      (((uint64_t)(v) & 3ULL) << TCR_IRGN1_SHIFT)

#define TCR_ORGN1_SHIFT   26
#define TCR_ORGN1(v)      (((uint64_t)(v) & 3ULL) << TCR_ORGN1_SHIFT)

#define TCR_SH1_SHIFT     28
#define TCR_SH1(v)        (((uint64_t)(v) & 3ULL) << TCR_SH1_SHIFT)

#define TCR_TG1_SHIFT     30
#define TCR_TG1(v)        (((uint64_t)(v) & 3ULL) << TCR_TG1_SHIFT)

#define TCR_IPS_SHIFT     32
#define TCR_IPS(v)        (((uint64_t)(v) & 7ULL) << TCR_IPS_SHIFT)

/* Constant Field Values */
#define TCR_T0SZ_VAL      28ULL             /* 36-bit VA, Level 2 walk base */
#define TCR_EPD0_VAL      0ULL              /* TTBR0 walks enabled */
#define TCR_IRGN0_WBWA    1ULL              /* Inner WB-WA-IS */
#define TCR_ORGN0_WBWA    1ULL              /* Outer WB-WA-IS */
#define TCR_SH0_INNER     3ULL              /* Inner Shareable */
#define TCR_TG0_16KB      2ULL              /* 0b10: 16 KB granule */

#define TCR_T1SZ_VAL      28ULL             /* 36-bit VA */
#define TCR_A1_VAL        0ULL              /* ASID in TTBR0 */
#define TCR_EPD1_VAL      1ULL              /* TTBR1 walks DISABLED */
#define TCR_IRGN1_WBWA    1ULL              /* Inner WB-WA-IS */
#define TCR_ORGN1_WBWA    1ULL              /* Outer WB-WA-IS */
#define TCR_SH1_INNER     3ULL              /* Inner Shareable */
#define TCR_TG1_16KB      1ULL              /* 0b01: 16 KB granule in TG1 encoding */

#define TCR_IPS_40BIT     2ULL              /* 0b010: 40-bit IPA (1 TB), matching PARange=2 */

#define TCR_VALUE ( \
	TCR_T0SZ(TCR_T0SZ_VAL) | \
	TCR_EPD0(TCR_EPD0_VAL) | \
	TCR_IRGN0(TCR_IRGN0_WBWA) | \
	TCR_ORGN0(TCR_ORGN0_WBWA) | \
	TCR_SH0(TCR_SH0_INNER) | \
	TCR_TG0(TCR_TG0_16KB) | \
	TCR_T1SZ(TCR_T1SZ_VAL) | \
	TCR_A1(TCR_A1_VAL) | \
	TCR_EPD1(TCR_EPD1_VAL) | \
	TCR_IRGN1(TCR_IRGN1_WBWA) | \
	TCR_ORGN1(TCR_ORGN1_WBWA) | \
	TCR_SH1(TCR_SH1_INNER) | \
	TCR_TG1(TCR_TG1_16KB) | \
	TCR_IPS(TCR_IPS_40BIT) \
)

_Static_assert(TCR_T0SZ(28) == 0x000000000000001cULL, "TCR T0SZ mismatch");
_Static_assert(TCR_IRGN0(1) == 0x0000000000000100ULL, "TCR IRGN0 mismatch");
_Static_assert(TCR_ORGN0(1) == 0x0000000000000400ULL, "TCR ORGN0 mismatch");
_Static_assert(TCR_SH0(3)   == 0x0000000000003000ULL, "TCR SH0 mismatch");
_Static_assert(TCR_TG0(2)   == 0x0000000000008000ULL, "TCR TG0 16KB mismatch");
_Static_assert(TCR_T1SZ(28) == 0x00000000001c0000ULL, "TCR T1SZ mismatch");
_Static_assert(TCR_EPD1(1)  == 0x0000000000800000ULL, "TCR EPD1 mismatch");
_Static_assert(TCR_IRGN1(1) == 0x0000000001000000ULL, "TCR IRGN1 mismatch");
_Static_assert(TCR_ORGN1(1) == 0x0000000004000000ULL, "TCR ORGN1 mismatch");
_Static_assert(TCR_SH1(3)   == 0x0000000030000000ULL, "TCR SH1 mismatch");
_Static_assert(TCR_TG1(1)   == 0x0000000040000000ULL, "TCR TG1 16KB mismatch");
_Static_assert(TCR_IPS(2)   == 0x0000000200000000ULL, "TCR IPS 40-bit mismatch");
_Static_assert(TCR_VALUE    == 0x00000002759cb51cULL, "TCR_VALUE 16KB mismatch");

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
void gold_core_mmu_test(struct stage1b_shared *shared)
{
	shared->current_el = (rsr("CurrentEL") >> 2) & 3;
	shared->midr = rsr("midr_el1");
	shared->mpidr = rsr("mpidr_el1");
	uint64_t mmfr0 = rsr("id_aa64mmfr0_el1");
	shared->mmfr0 = mmfr0;
	uint64_t tgran16 = (mmfr0 >> 20) & 0xf;
	shared->tgran16 = tgran16;

	uint64_t sctlr_init = rsr("sctlr_el1");
	shared->sctlr_before = sctlr_init;
	shared->stage_marker = STAGE_1B_INIT;
	shared->mmu_test_result = 0;

	/* Step 0: Abort if TGran16 is not supported */
	if (tgran16 == 0) {
		shared->stage_marker = STAGE_1B_ABORT_NO_TG16;
		clean_and_invalidate_range((uintptr_t)shared, (uintptr_t)shared + sizeof(*shared));
		__asm__ volatile("dsb sy; sev");
		for (;;) __asm__ volatile("wfe");
	}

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
	 * Region 1: Shim image, stacks, and shared struct (around 0x80080000 - 0x800C0000)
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
	 * Mapped as Normal Non-Cacheable (NC_FLAGS)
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
	 * Mapped as Device-nGnRnE (DEV_FLAGS)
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

	/* Flush page tables to Point of Coherency (PoC) */
	clean_and_invalidate_range((uintptr_t)pt_pool, (uintptr_t)pt_pool + sizeof(pt_pool));
	clean_and_invalidate_range(img_lo, img_hi);

	/* Step A: Signal tables built to shared struct */
	shared->stage_marker = STAGE_1B_TABLES_BUILT;
	clean_and_invalidate_range((uintptr_t)shared, (uintptr_t)shared + sizeof(*shared));
	__asm__ volatile("dsb sy; sev" ::: "memory");

	/* Architectural Barrier Sequence before Register Programming */
	__asm__ volatile(
		"dsb sy\n"
		"isb\n"
		"tlbi vmalle1\n"
		"dsb sy\n"
		"isb\n"
		::: "memory"
	);

	/* 3. Install MAIR, TCR, and TTBR0 */
	wsr("mair_el1", MAIR_VAL);
	wsr("tcr_el1", TCR_VALUE);
	wsr("ttbr0_el1", (uintptr_t)l2);
	__asm__ volatile("isb" ::: "memory");

	/* Read back programmed registers */
	shared->mair_readback = rsr("mair_el1");
	shared->tcr_readback = rsr("tcr_el1");
	shared->ttbr0_readback = rsr("ttbr0_el1");

	/* Step B: Signal registers programmed & read back to shared struct */
	shared->stage_marker = STAGE_1B_REGS_SET;
	clean_and_invalidate_range((uintptr_t)shared, (uintptr_t)shared + sizeof(*shared));
	__asm__ volatile("dsb sy; sev" ::: "memory");

	/* Step C: Transition to MMU-on and park directly in assembly WFE loop (NEVER RETURNS TO C) */
	gold_mmu_enable_and_park(shared);
}

void exc_handler(int slot, uint64_t *regs)
{
	(void)regs;
	uint64_t el = (rsr("CurrentEL") >> 2) & 3;
	con_clear(0x00800000U);
	con_str("PANIC", "UNEXPECTED TRAP IN STAGE 1B PRIMARY");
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

void stage1b_main(uintptr_t dtb_from_abl)
{
	(void)dtb_from_abl;

	/* 1. Initialize persistent ramoops log channel */
	pstore_init();
	pstore_write("=== LAVENDER STAGE 1B START ===\n");

	/* 2. Initialize console */
	con_init(4);
	con_clear(DARK_BG);
	con_draw_test_pattern();

	con_str("STAGE 1B", "GOLD CORE 0x100 16KB MMU DIAGNOSTIC");
	con_str("TARGET", "KRYO 260 GOLD (reg 0x100)");
	con_skip();

	/* Print decoded TCR fields */
	con_str("TCR DECODE", "0x00000002759CB51C (16KB GRANULE)");
	con_hex2("T0SZ/TG0", "T0SZ=28", 28, "TG0=16KB (0b10)", 2);
	con_hex2("IRGN0/ORGN0", "IRGN0=WBWA", 1, "ORGN0=WBWA", 1);
	con_hex2("SH0/IPS", "SH0=Inner", 3, "IPS=40bit (0b010)", 2);
	con_hex2("T1SZ/TG1", "T1SZ=28", 28, "TG1=16KB (0b01)", 1);
	con_str("EPD1/SH1", "EPD1=1 (TTBR1 Disabled), SH1=Inner");
	con_skip();

	pstore_write("[1B] TCR_EL1: 0x00000002759CB51C (T0SZ=28, TG0=0b10 [16KB], IRGN0=ORGN0=1 [WBWA], SH0=3 [Inner], EPD1=1, TG1=0b01 [16KB], IPS=2 [40bit])\n");
	pstore_write("[1B] SCTLR_EL1: Init=0x00C00800, Target=0x00C01805 (M=1, C=1, I=1)\n");

	struct stage1b_shared *shared = (struct stage1b_shared *)get_stage1b_shared_pa();
	uint64_t sec_entry = get_stage1b_secondary_entry_pa();

	/* Verify PSCI conduit is smc */
	struct fdt_psci_info psci_info;
	int psci_smc_valid = 0;
	if (fdt_is_valid(stage1b_boot_info.x0)) {
		if (fdt_get_psci(stage1b_boot_info.x0, &psci_info) && streq(psci_info.method, "smc")) {
			psci_smc_valid = 1;
		}
	}

	if (!psci_smc_valid) {
		con_str("PSCI ERROR", "CONDUIT NOT SMC (ABORTING)");
		pstore_write("[1B] ABORT: PSCI conduit not SMC\n");
		for (;;) __asm__ volatile("wfe");
	}

	con_hex("SEC ENTRY PA", sec_entry);
	con_hex("SHARED STRUCT PA", (uintptr_t)shared);

	/* Initialize shared struct */
	shared->stage_marker = 0;
	shared->mmu_test_result = 0;
	shared->exc_slot = 0;
	clean_and_invalidate_range((uintptr_t)shared, (uintptr_t)shared + sizeof(*shared));

	/* 8-second visual pause before waking Gold core */
	con_page(8000);
	con_str("STAGE 1B", "GOLD CORE 0x100 MMU EXECUTION");

	int64_t ret = psci_call(PSCI_0_2_FN64_CPU_ON, 0x100, sec_entry, (uintptr_t)shared);
	con_hex("CPU_ON_64 RET", (uint64_t)ret);
	pstore_write("[1B] CPU_ON_64 called for 0x100\n");

	/* Bounded wait for Gold Core MMU test (5 seconds) */
	uint64_t freq = rsr("cntfrq_el0");
	if (freq == 0) freq = 19200000ULL;
	uint64_t timeout_ticks = freq * 5;
	uint64_t t_start = rsr("cntvct_el0");
	int test_complete = 0;

	while ((rsr("cntvct_el0") - t_start) < timeout_ticks) {
		clean_and_invalidate_range((uintptr_t)shared, (uintptr_t)shared + sizeof(*shared));
		if (shared->stage_marker == STAGE_1B_DONE ||
		    shared->stage_marker == STAGE_1B_ABORT_NO_TG16 ||
		    shared->stage_marker == STAGE_1B_EXC) {
			test_complete = 1;
			break;
		}
		__asm__ volatile("wfe");
	}

	clean_and_invalidate_range((uintptr_t)shared, (uintptr_t)shared + sizeof(*shared));

	/* =========================================================================
	 * FINAL SUMMARY PAGE (Stays on screen indefinitely)
	 * ========================================================================= */
	con_page(8000); /* 8-second pause before presenting results */

	con_str("=== STAGE 1B ===", "GOLD CORE 16KB MMU RESULTS");
	con_hex("STAGE MARKER", shared->stage_marker);

	if (shared->stage_marker == STAGE_1B_ABORT_NO_TG16) {
		con_str("STATUS", "ABORTED: GOLD CORE TGran16 = 0");
		pstore_write("[1B] ABORT: Gold core reported TGran16 = 0!\n");
	} else if (shared->stage_marker == STAGE_1B_EXC) {
		con_str("STATUS", "EXCEPTION TRAPPED ON GOLD CORE");
		con_hex("EXC SLOT", shared->exc_slot);
		con_hex("EXC ESR", shared->exc_esr);
		con_hex("EXC FAR", shared->exc_far);
		con_hex("EXC ELR", shared->exc_elr);
		pstore_write("[1B] EXCEPTION trapped on Gold core!\n");
	} else if (test_complete && shared->mmu_test_result == 1) {
		con_str("STATUS", "16KB MMU TEST PASSED!");
		con_hex("GOLD CURRENTEL", shared->current_el);
		con_hex("GOLD MIDR", shared->midr);
		con_hex("GOLD MPIDR", shared->mpidr);
		con_hex("GOLD MMFR0", shared->mmfr0);
		con_hex("GOLD TGRAN16", shared->tgran16);
		con_hex("SCTLR BEFORE", shared->sctlr_before);
		con_hex("MAIR READBACK", shared->mair_readback);
		con_hex("TCR READBACK", shared->tcr_readback);
		con_hex("TTBR0 READBACK", shared->ttbr0_readback);
		con_hex("SCTLR AFTER MMU", shared->sctlr_after_mmu);
		con_hex("MMU RESULT", shared->mmu_test_result);
		con_str("MMU TRANSLATION", "ACTIVE & PRESERVED (NO TEARDOWN)");
		con_str("GOLD CORE 0x100", "PARKED IN MMU-ENABLED WFE LOOP");
		con_skip();
		con_str("VERDICT", "16KB MMU IDENTITY TRANSLATION PROVEN!");
		pstore_write("[1B] 16KB MMU TEST PASSED on Gold Core 0x100 (MMU active, parked in WFE)!\n");
	} else {
		con_str("STATUS", "TIMEOUT WAITING FOR GOLD CORE");
		con_hex("LAST STAGE", shared->stage_marker);
		pstore_write("[1B] TIMEOUT waiting for Gold Core 0x100 MMU test\n");
	}

	con_str("SCREEN STATUS", "STAYING ON SCREEN (TAKE PHOTO)");
	pstore_write("=== STAGE 1B COMPLETE ===\n");
	con_flush_fb();

	/* Stay on screen indefinitely */
	for (;;) {
		__asm__ volatile("wfe");
	}
}

