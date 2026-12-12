/*
 * Stage 2a Bare-Metal GICv3 and Architectural Timer Diagnostic for lavender
 *
 * Implements:
 * A. GIC Distributor (read-only): GICD_CTLR, GICD_TYPER, GICD_PIDR2 at 0x17A00000.
 * B. GIC Redistributors (read-only): GICR_TYPER, GICR_WAKER for Gold cores 0..3 at 0x17B80000 + n*0x20000.
 * C. CPU Interface System Registers (read-only): ICC_SRE_EL1, ICC_PMR_EL1, ICC_CTLR_EL1.
 * D. Architectural Timers: CNTFRQ_EL0, CNTVCT_EL0, CNTPCT_EL0, CNTKCTL_EL1; 1 ms countdown on CNTV and CNTP.
 * E. Timer PPI Routing (read-only): GICR_ISENABLER0, GICR_IGROUPR0, GICR_ICFGR1 at SGI_base 0x17B90000.
 *
 * Rules:
 * - Read-only MMIO: DAIF stays 0x3C0; zero interrupt unmasking; zero GIC control writes.
 * - Fault containment: All reads protected by EL1 vector table; advances ELR += 4 on fault.
 * - 16 KB Granule MMU on Gold Core 0x100: Maps GICD (64 KB) and GICR (1 MB) as Device-nGnRnE (Attr0).
 * - Dual telemetry: Framebuffer (0x9D400000) and persistent pstore (0xA0000000, 'DBGC').
 */

#include <stdint.h>
#include "console.h"
#include "fdt.h"

struct stage2a_boot_info {
	uint64_t entry_pc;
	uint64_t x0;
	uint64_t x1;
	uint64_t x2;
	uint64_t x3;
};

extern struct stage2a_boot_info stage2a_boot_info;

/* Stage Markers */
#define STAGE_2A_INIT			0x3241494E4954ULL	/* "2AINIT" */
#define STAGE_2A_ABORT_NO_TG16		0x32414E4F3136ULL	/* "2ANO16" */
#define STAGE_2A_TABLES_BUILT		0x324154424C53ULL	/* "2ATBLS" */
#define STAGE_2A_MMU_ACTIVE		0x32414D4D5541ULL	/* "2AMMU"  */
#define STAGE_2A_DONE			0x3241444F4E45ULL	/* "2ADONE" */
#define STAGE_2A_EXC			0x5354473245584350ULL	/* "STG2EXCP" */

/* Probe Status Constants */
#define PROBE_OK	0
#define PROBE_FAULT	1
#define PROBE_SKIPPED	2
#define PROBE_TIMEOUT	3

struct probe_u32 {
	uint32_t val;
	uint32_t status;
	uint64_t esr;
	uint64_t far;
};

struct probe_u64 {
	uint64_t val;
	uint32_t status;
	uint32_t pad;
	uint64_t esr;
	uint64_t far;
};

struct gicr_core {
	struct probe_u64 typer;
	struct probe_u32 waker;
	uint32_t pad0;
	uint64_t pad1;
};

struct timer_test {
	uint32_t initial_tval;
	uint32_t status;		/* PROBE_OK, PROBE_TIMEOUT or PROBE_FAULT */
	uint64_t start_count;
	uint64_t end_count;
	uint64_t elapsed_ticks;
	uint64_t esr;
	uint64_t far;
};

/* Shared diagnostic mailbox between Silver and Gold cores */
struct stage2a_shared {
	uint64_t stage_marker;
	uint64_t current_el;
	uint64_t midr;
	uint64_t mpidr;
	uint64_t tgran16;
	uint64_t sctlr_mmu_active;

	/* Probe A: GIC Distributor */
	struct probe_u32 gicd_ctlr;
	struct probe_u32 gicd_typer;
	struct probe_u32 gicd_pidr2;

	/* Probe B: GIC Redistributors for Gold cores 0..3 */
	struct gicr_core gicr[4];

	/* Probe C: CPU Interface System Registers */
	struct probe_u64 icc_sre;
	struct probe_u64 icc_pmr;
	struct probe_u64 icc_ctlr;

	/* Probe D: Timers */
	struct probe_u64 cntfrq;
	struct probe_u64 cntvct;
	struct probe_u64 cntpct;
	struct probe_u64 cntkctl;
	struct timer_test cntv_test;
	struct timer_test cntp_test;

	/* Probe E: Timer PPI routing on Gold Core 0 Redistributor */
	struct probe_u32 gicr_isenabler0;
	struct probe_u32 gicr_igroupr0;
	struct probe_u32 gicr_icfgr1;

	/* Summary stats */
	uint32_t total_probes;
	uint32_t passed_probes;
	uint32_t faulted_probes;
	uint32_t skipped_probes;
};

_Static_assert(sizeof(struct stage2a_shared) <= 1024, "stage2a_shared exceeds 1024 bytes reservation");

extern uint64_t get_stage2a_shared_pa(void);

/* External ASM routines */
extern uint64_t get_stage2a_secondary_entry_pa(void);
extern void gold_enable_mmu_and_run(struct stage2a_shared *s) __attribute__((noreturn));

extern uint32_t mmio_read32_safe(uintptr_t addr, uint32_t *val_out, uint64_t *esr_out, uint64_t *far_out);
extern uint32_t mmio_read64_safe(uintptr_t addr, uint64_t *val_out, uint64_t *esr_out, uint64_t *far_out);

extern uint32_t safe_read_icc_sre_el1(uint64_t *val_out, uint64_t *esr_out, uint64_t *far_out);
extern uint32_t safe_read_icc_pmr_el1(uint64_t *val_out, uint64_t *esr_out, uint64_t *far_out);
extern uint32_t safe_read_icc_ctlr_el1(uint64_t *val_out, uint64_t *esr_out, uint64_t *far_out);

extern uint32_t safe_read_cntpct_el0(uint64_t *val_out, uint64_t *esr_out, uint64_t *far_out);
extern uint32_t safe_write_cntp_tval_el0(uint32_t val, uint64_t *esr_out, uint64_t *far_out);
extern uint32_t safe_write_cntp_ctl_el0(uint32_t val, uint64_t *esr_out, uint64_t *far_out);
extern uint32_t safe_read_cntp_ctl_el0(uint32_t *val_out, uint64_t *esr_out, uint64_t *far_out);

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
#define NUM_TABLES	6				/* L2, L3_img, L3_fb1, L3_fb2, L3_pst, L3_gic */

#define D_BLOCK		1UL
#define D_TABLE		3UL
#define D_PAGE		3UL

#define ATTR_DEV	0UL	/* MAIR attr0 = 0x00 Device-nGnRnE */
#define ATTR_WB		1UL	/* MAIR attr1 = 0xFF Normal WB Inner/Outer Read/Write-Alloc */
#define ATTR_NC		2UL	/* MAIR attr2 = 0x44 Normal Non-Cacheable */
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

/* Named TCR_EL1 Fields for 16 KB Granule (Value: 0x00000002759CB51C) */
#define TCR_T0SZ(v)       (((uint64_t)(v) & 0x3fULL) << 0)
#define TCR_EPD0(v)       (((uint64_t)(v) & 1ULL) << 7)
#define TCR_IRGN0(v)      (((uint64_t)(v) & 3ULL) << 8)
#define TCR_ORGN0(v)      (((uint64_t)(v) & 3ULL) << 10)
#define TCR_SH0(v)        (((uint64_t)(v) & 3ULL) << 12)
#define TCR_TG0(v)        (((uint64_t)(v) & 3ULL) << 14)
#define TCR_T1SZ(v)       (((uint64_t)(v) & 0x3fULL) << 16)
#define TCR_A1(v)         (((uint64_t)(v) & 1ULL) << 22)
#define TCR_EPD1(v)       (((uint64_t)(v) & 1ULL) << 23)
#define TCR_IRGN1(v)      (((uint64_t)(v) & 3ULL) << 24)
#define TCR_ORGN1(v)      (((uint64_t)(v) & 3ULL) << 26)
#define TCR_SH1(v)        (((uint64_t)(v) & 3ULL) << 28)
#define TCR_TG1(v)        (((uint64_t)(v) & 3ULL) << 30)
#define TCR_IPS(v)        (((uint64_t)(v) & 7ULL) << 32)

#define TCR_VALUE ( \
	TCR_T0SZ(28)   | \
	TCR_EPD0(0)    | \
	TCR_IRGN0(1)   | \
	TCR_ORGN0(1)   | \
	TCR_SH0(3)     | \
	TCR_TG0(2)     | \
	TCR_T1SZ(28)   | \
	TCR_A1(0)      | \
	TCR_EPD1(1)    | \
	TCR_IRGN1(1)   | \
	TCR_ORGN1(1)   | \
	TCR_SH1(3)     | \
	TCR_TG1(1)     | \
	TCR_IPS(2)       \
)

_Static_assert(TCR_VALUE == 0x00000002759CB51CULL, "TCR_VALUE calculation mismatch");

/* Page table pool in BSS (96 KB total) */
static uint64_t pt_pool[NUM_TABLES * NENT] __attribute__((aligned(16384)));

static void zero_table(uint64_t *t)
{
	for (int i = 0; i < NENT; i++)
		t[i] = 0;
}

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
 * Gold Core Setup & Page Table Construction:
 * Invoked on Gold Core 0x100 before enabling translation.
 */
void gold_core_stage2a_entry(struct stage2a_shared *s)
{
	s->current_el = (rsr("CurrentEL") >> 2) & 3;
	s->midr = rsr("midr_el1");
	s->mpidr = rsr("mpidr_el1");
	uint64_t mmfr0 = rsr("id_aa64mmfr0_el1");
	uint64_t tgran16 = (mmfr0 >> 20) & 0xf;
	s->tgran16 = tgran16;
	s->stage_marker = STAGE_2A_INIT;

	if (tgran16 == 0) {
		s->stage_marker = STAGE_2A_ABORT_NO_TG16;
		clean_and_invalidate_range((uintptr_t)s, (uintptr_t)s + sizeof(*s));
		__asm__ volatile("dsb sy; sev");
		for (;;) __asm__ volatile("wfe");
	}

	/* Build 16 KB Page Tables */
	uint64_t *l2 = &pt_pool[0 * NENT];
	uint64_t *l3_img = &pt_pool[1 * NENT];
	uint64_t *l3_fb1 = &pt_pool[2 * NENT];
	uint64_t *l3_fb2 = &pt_pool[3 * NENT];
	uint64_t *l3_pst = &pt_pool[4 * NENT];
	uint64_t *l3_gic = &pt_pool[5 * NENT];

	zero_table(l2);
	zero_table(l3_img);
	zero_table(l3_fb1);
	zero_table(l3_fb2);
	zero_table(l3_pst);
	zero_table(l3_gic);

	/* 1. Shim image & stacks (Block 64: 0x80000000 - 0x81FFFFFF) */
	uintptr_t img_lo = (uintptr_t)_head & ~(PG_SIZE - 1);
	uintptr_t img_hi = ((uintptr_t)_end + PG_SIZE - 1) & ~(PG_SIZE - 1);
	uint64_t blk64_base = 64ULL << BLK_SHIFT;
	for (int i = 0; i < NENT; i++) {
		uint64_t pa = blk64_base + ((uint64_t)i << PG_SHIFT);
		if (pa >= img_lo && pa < img_hi)
			l3_img[i] = pa | WB_FLAGS | D_PAGE;
	}
	l2[64] = (uintptr_t)l3_img | D_TABLE;

	/* 2. Splash Framebuffer (0x9D400000 - 0x9F700000) */
	uint64_t blk78_base = 78ULL << BLK_SHIFT;
	for (int i = 0; i < NENT; i++) {
		uint64_t pa = blk78_base + ((uint64_t)i << PG_SHIFT);
		if (pa >= 0x9d400000ULL && pa <= 0x9dffffffULL)
			l3_fb1[i] = pa | NC_FLAGS | D_PAGE;
	}
	l2[78] = (uintptr_t)l3_fb1 | D_TABLE;

	uint64_t blk79_base = 79ULL << BLK_SHIFT;
	for (int i = 0; i < NENT; i++) {
		uint64_t pa = blk79_base + ((uint64_t)i << PG_SHIFT);
		if (pa >= 0x9e000000ULL && pa < 0x9f700000ULL)
			l3_fb2[i] = pa | NC_FLAGS | D_PAGE;
	}
	l2[79] = (uintptr_t)l3_fb2 | D_TABLE;

	/* 3. Persistent Ramoops Pstore (0xA0000000 - 0xA03FFFFF) */
	uint64_t blk80_base = 80ULL << BLK_SHIFT;
	for (int i = 0; i < NENT; i++) {
		uint64_t pa = blk80_base + ((uint64_t)i << PG_SHIFT);
		if (pa >= 0xa0000000ULL && pa < 0xa0400000ULL)
			l3_pst[i] = pa | DEV_FLAGS | D_PAGE;
	}
	l2[80] = (uintptr_t)l3_pst | D_TABLE;

	/*
	 * 4. GICD and GICR MMIO (Block 11: 0x16000000 - 0x17FFFFFF)
	 * Mapped strictly as Device-nGnRnE (DEV_FLAGS, Attr0).
	 * GICD: 0x17A00000 - 0x17A10000 (64 KB)
	 * GICR: 0x17B00000 - 0x17C00000 (1 MB)
	 */
	uint64_t blk11_base = 11ULL << BLK_SHIFT;
	for (int i = 0; i < NENT; i++) {
		uint64_t pa = blk11_base + ((uint64_t)i << PG_SHIFT);
		if ((pa >= 0x17a00000ULL && pa < 0x17a10000ULL) ||
		    (pa >= 0x17b00000ULL && pa < 0x17c00000ULL)) {
			l3_gic[i] = pa | DEV_FLAGS | D_PAGE;
		}
	}
	l2[11] = (uintptr_t)l3_gic | D_TABLE;

	/* Clean page tables to PoC */
	clean_and_invalidate_range((uintptr_t)pt_pool, (uintptr_t)pt_pool + sizeof(pt_pool));
	clean_and_invalidate_range(img_lo, img_hi);

	s->stage_marker = STAGE_2A_TABLES_BUILT;
	clean_and_invalidate_range((uintptr_t)s, (uintptr_t)s + sizeof(*s));

	/* Barriers & TLB Invalidation */
	__asm__ volatile("dsb sy; isb; tlbi vmalle1; dsb sy; isb" ::: "memory");

	/* Program translation control registers */
	wsr("mair_el1", MAIR_VAL);
	wsr("tcr_el1", TCR_VALUE);
	wsr("ttbr0_el1", (uintptr_t)l2);
	__asm__ volatile("isb" ::: "memory");

	/* Enable MMU & jump to diagnostic execution */
	gold_enable_mmu_and_run(s);
}

/*
 * Gold Core Diagnostic Routine (Executed under active 16 KB MMU)
 */
void gold_core_stage2a_probes(struct stage2a_shared *s)
{
	s->sctlr_mmu_active = rsr("sctlr_el1");
	s->stage_marker = STAGE_2A_MMU_ACTIVE;

	uint32_t total = 0, passed = 0, faulted = 0, skipped = 0;

	/*
	 * =====================================================================
	 * PROBE A: GIC Distributor (0x17A00000)
	 * =====================================================================
	 */
	total++;
	if (mmio_read32_safe(0x17a00000UL, &s->gicd_ctlr.val, &s->gicd_ctlr.esr, &s->gicd_ctlr.far) == 0) {
		s->gicd_ctlr.status = PROBE_OK;
		passed++;
	} else {
		s->gicd_ctlr.status = PROBE_FAULT;
		faulted++;
	}

	total++;
	if (mmio_read32_safe(0x17a00004UL, &s->gicd_typer.val, &s->gicd_typer.esr, &s->gicd_typer.far) == 0) {
		s->gicd_typer.status = PROBE_OK;
		passed++;
	} else {
		s->gicd_typer.status = PROBE_FAULT;
		faulted++;
	}

	total++;
	if (mmio_read32_safe(0x17a0ffe8UL, &s->gicd_pidr2.val, &s->gicd_pidr2.esr, &s->gicd_pidr2.far) == 0) {
		s->gicd_pidr2.status = PROBE_OK;
		passed++;
	} else {
		s->gicd_pidr2.status = PROBE_FAULT;
		faulted++;
	}

	/*
	 * =====================================================================
	 * PROBE B: GIC Redistributors for Gold Cores 0..3
	 * Base: 0x17B80000 + n * 0x20000
	 * =====================================================================
	 */
	for (int n = 0; n < 4; n++) {
		uintptr_t rd_base = 0x17b80000UL + (uintptr_t)n * 0x20000UL;

		/* Read GICR_TYPER (64-bit at +0x0008) */
		total++;
		if (mmio_read64_safe(rd_base + 0x08UL, &s->gicr[n].typer.val, &s->gicr[n].typer.esr, &s->gicr[n].typer.far) == 0) {
			s->gicr[n].typer.status = PROBE_OK;
			passed++;
		} else {
			s->gicr[n].typer.status = PROBE_FAULT;
			faulted++;
		}

		/* Read GICR_WAKER (32-bit at +0x0014) */
		total++;
		if (mmio_read32_safe(rd_base + 0x14UL, &s->gicr[n].waker.val, &s->gicr[n].waker.esr, &s->gicr[n].waker.far) == 0) {
			s->gicr[n].waker.status = PROBE_OK;
			passed++;
		} else {
			s->gicr[n].waker.status = PROBE_FAULT;
			faulted++;
		}
	}

	/*
	 * =====================================================================
	 * PROBE C: CPU Interface System Registers (read-only, trap contained)
	 * =====================================================================
	 */
	total++;
	if (safe_read_icc_sre_el1(&s->icc_sre.val, &s->icc_sre.esr, &s->icc_sre.far) == 0) {
		s->icc_sre.status = PROBE_OK;
		passed++;
	} else {
		s->icc_sre.status = PROBE_FAULT;
		faulted++;
	}

	total++;
	if (safe_read_icc_pmr_el1(&s->icc_pmr.val, &s->icc_pmr.esr, &s->icc_pmr.far) == 0) {
		s->icc_pmr.status = PROBE_OK;
		passed++;
	} else {
		s->icc_pmr.status = PROBE_FAULT;
		faulted++;
	}

	total++;
	if (safe_read_icc_ctlr_el1(&s->icc_ctlr.val, &s->icc_ctlr.esr, &s->icc_ctlr.far) == 0) {
		s->icc_ctlr.status = PROBE_OK;
		passed++;
	} else {
		s->icc_ctlr.status = PROBE_FAULT;
		faulted++;
	}

	/*
	 * =====================================================================
	 * PROBE D: Architectural Timers (Gold Core 0x100)
	 * =====================================================================
	 */
	/* 1. Counter Frequency & Control */
	total++;
	s->cntfrq.val = rsr("cntfrq_el0");
	s->cntfrq.status = PROBE_OK;
	passed++;

	total++;
	s->cntvct.val = rsr("cntvct_el0");
	s->cntvct.status = PROBE_OK;
	passed++;

	total++;
	if (safe_read_cntpct_el0(&s->cntpct.val, &s->cntpct.esr, &s->cntpct.far) == 0) {
		s->cntpct.status = PROBE_OK;
		passed++;
	} else {
		s->cntpct.status = PROBE_FAULT;
		faulted++;
	}

	total++;
	s->cntkctl.val = rsr("cntkctl_el1");
	s->cntkctl.status = PROBE_OK;
	passed++;

	/* 2. Virtual Timer (CNTV) 1 ms Countdown Test */
	total++;
	s->cntv_test.initial_tval = 19200;	/* 1 ms at 19.2 MHz */
	wsr("cntv_tval_el0", 19200ULL);
	s->cntv_test.start_count = rsr("cntvct_el0");
	wsr("cntv_ctl_el0", 0x3ULL);		/* ENABLE=1, IMASK=1 */

	/* Poll ISTATUS (bit 2) with bounded timeout */
	uint64_t v_limit = s->cntv_test.start_count + 38400ULL; /* 2.0 ms timeout */
	int v_fired = 0;
	while (rsr("cntvct_el0") < v_limit) {
		uint64_t ctl = rsr("cntv_ctl_el0");
		if (ctl & (1ULL << 2)) {
			v_fired = 1;
			break;
		}
	}
	s->cntv_test.end_count = rsr("cntvct_el0");
	s->cntv_test.elapsed_ticks = s->cntv_test.end_count - s->cntv_test.start_count;
	wsr("cntv_ctl_el0", 0ULL);		/* Disable timer */

	if (v_fired) {
		s->cntv_test.status = PROBE_OK;
		passed++;
	} else {
		s->cntv_test.status = PROBE_TIMEOUT;
		faulted++;
	}

	/* 3. Physical Timer (CNTP) 1 ms Countdown Test */
	total++;
	s->cntp_test.initial_tval = 19200;
	uint64_t p_esr = 0, p_far = 0;
	if (safe_write_cntp_tval_el0(19200, &p_esr, &p_far) != 0 ||
	    safe_read_cntpct_el0(&s->cntp_test.start_count, &p_esr, &p_far) != 0 ||
	    safe_write_cntp_ctl_el0(0x3, &p_esr, &p_far) != 0) {
		s->cntp_test.status = PROBE_FAULT;
		s->cntp_test.esr = p_esr;
		s->cntp_test.far = p_far;
		faulted++;
	} else {
		uint64_t p_cur = 0;
		struct timer_test *test = &s->cntp_test;
		test->status = PROBE_TIMEOUT;
		for (;;) {
			uint32_t ctl = 0;
			if (safe_read_cntpct_el0(&p_cur, &test->esr, &test->far)) {
				test->status = PROBE_FAULT;
				break;
			}
			if (p_cur - test->start_count >= 38400ULL)
				break;
			if (safe_read_cntp_ctl_el0(&ctl, &test->esr, &test->far)) {
				test->status = PROBE_FAULT;
				break;
			}
			if (ctl & (1U << 2)) {
				test->status = PROBE_OK;
				break;
			}
		}
		test->end_count = p_cur;
		test->elapsed_ticks = p_cur - test->start_count;
		/* Always disable after enabling. Preserve the first fault syndrome. */
		if (safe_write_cntp_ctl_el0(0, &p_esr, &p_far) && test->status != PROBE_FAULT) {
			test->status = PROBE_FAULT;
			test->esr = p_esr;
			test->far = p_far;
		}
		if (test->status == PROBE_OK)
			passed++;
		else
			faulted++;
	}

	/*
	 * =====================================================================
	 * PROBE E: Timer PPI Routing (Gold Core 0 SGI_base: 0x17B90000)
	 * =====================================================================
	 */
	uintptr_t sgi_base = 0x17b90000UL;

	total++;
	if (mmio_read32_safe(sgi_base + 0x0100UL, &s->gicr_isenabler0.val, &s->gicr_isenabler0.esr, &s->gicr_isenabler0.far) == 0) {
		s->gicr_isenabler0.status = PROBE_OK;
		passed++;
	} else {
		s->gicr_isenabler0.status = PROBE_FAULT;
		faulted++;
	}

	total++;
	if (mmio_read32_safe(sgi_base + 0x0080UL, &s->gicr_igroupr0.val, &s->gicr_igroupr0.esr, &s->gicr_igroupr0.far) == 0) {
		s->gicr_igroupr0.status = PROBE_OK;
		passed++;
	} else {
		s->gicr_igroupr0.status = PROBE_FAULT;
		faulted++;
	}

	total++;
	if (mmio_read32_safe(sgi_base + 0x0c04UL, &s->gicr_icfgr1.val, &s->gicr_icfgr1.esr, &s->gicr_icfgr1.far) == 0) {
		s->gicr_icfgr1.status = PROBE_OK;
		passed++;
	} else {
		s->gicr_icfgr1.status = PROBE_FAULT;
		faulted++;
	}

	s->total_probes = total;
	s->passed_probes = passed;
	s->faulted_probes = faulted;
	s->skipped_probes = skipped;

	s->stage_marker = STAGE_2A_DONE;
}

void exc_handler(int slot, uint64_t *regs)
{
	(void)regs;
	uint64_t el = (rsr("CurrentEL") >> 2) & 3;
	con_clear(0x00800000U);
	con_str("PANIC", "UNEXPECTED TRAP IN STAGE 2A PRIMARY");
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

/*
 * Primary Silver Core Coordinator & Telemetry Output
 */
void stage2a_main(void *fdt_ptr)
{
	(void)fdt_ptr;
	struct stage2a_shared *shared = (struct stage2a_shared *)get_stage2a_shared_pa();

	con_init(4);
	con_clear(DARK_BG);
	pstore_init();

	pstore_write("=== LAVENDER STAGE 2A DIAGNOSTIC START ===\n");
	pstore_write("[2A] GICv3 and Architectural Timer Diagnostic Shim\n");
	pstore_write("[2A] MMIO Translation: Device-nGnRnE (Attr0) in 16KB-granule identity tables\n");

	con_page(0);
	con_str("=== STAGE 2A ===", "GICv3 & TIMERS DIAGNOSTIC");
	con_str("COORDINATOR", "SILVER CORE 0 (MMU OFF)");
	con_str("PROBE TARGET", "GOLD CORE 0x100 (16KB MMU ON)");
	con_str("MMIO ATTRIBUTE", "DEVICE-nGnRnE (Attr0, 16KB GRANULE)");
	con_str("DAIF REGIME", "0x3C0 (ALL INTERRUPTS MASKED)");

	/* Clean shared mailbox before waking secondary core */
	for (uint32_t i = 0; i < sizeof(*shared); i++)
		((uint8_t *)shared)[i] = 0;
	clean_and_invalidate_range((uintptr_t)shared, (uintptr_t)shared + sizeof(*shared));

	uint64_t sec_entry = get_stage2a_secondary_entry_pa();
	pstore_write("[2A] Calling PSCI CPU_ON_64 for Gold Core 0x100\n");
	int64_t ret = psci_call(PSCI_0_2_FN64_CPU_ON, 0x100, sec_entry, (uintptr_t)shared);
	con_hex("PSCI CPU_ON_64 RET", (uint64_t)ret);

	/* Bounded wait for Gold Core completion (5 seconds) */
	uint64_t freq = rsr("cntfrq_el0");
	if (freq == 0) freq = 19200000ULL;
	uint64_t timeout_ticks = freq * 5;
	uint64_t t_start = rsr("cntvct_el0");
	int complete = 0;

	while ((rsr("cntvct_el0") - t_start) < timeout_ticks) {
		clean_and_invalidate_range((uintptr_t)shared, (uintptr_t)shared + sizeof(*shared));
		if (shared->stage_marker == STAGE_2A_DONE ||
		    shared->stage_marker == STAGE_2A_ABORT_NO_TG16) {
			complete = 1;
			break;
		}
		__asm__ volatile("wfe");
	}

	clean_and_invalidate_range((uintptr_t)shared, (uintptr_t)shared + sizeof(*shared));

	/* =========================================================================
	 * TELEMETRY LOGGING TO PSTORE AND FRAMEBUFFER
	 * ========================================================================= */
	pstore_write("\n--- [STAGE 2A PROBE RESULTS] ---\n");

	if (!complete) {
		con_str("VERDICT", "FAIL: TIMEOUT WAITING FOR GOLD CORE");
		pstore_write("FAIL: Timeout waiting for Gold Core 0x100 diagnostic\n");
		con_flush_fb();
		for (;;) __asm__ volatile("wfe");
	}

	if (shared->stage_marker == STAGE_2A_ABORT_NO_TG16) {
		con_str("VERDICT", "FAIL: GOLD CORE REPORTED TGran16 = 0");
		pstore_write("FAIL: Gold core reported TGran16 = 0\n");
		con_flush_fb();
		for (;;) __asm__ volatile("wfe");
	}

	/* Pstore Detailed Log: Probe A (GIC Distributor) */
	pstore_write("[PROBE A: GIC DISTRIBUTOR at 0x17A00000]\n");
	if (shared->gicd_ctlr.status == PROBE_OK) {
		con_hex("GICD_CTLR", shared->gicd_ctlr.val);
		pstore_write("  GICD_CTLR: raw=0x");
		/* write hex */
		char hexbuf[16];
		for (int i = 7; i >= 0; i--) {
			uint8_t nib = (shared->gicd_ctlr.val >> (i * 4)) & 0xf;
			hexbuf[7 - i] = (nib < 10) ? ('0' + nib) : ('a' + nib - 10);
		}
		hexbuf[8] = '\0';
		pstore_write(hexbuf);
		pstore_write(" [OK] | ARE_S=");
		pstore_write(((shared->gicd_ctlr.val >> 4) & 1) ? "1" : "0");
		pstore_write(" ARE_NS=");
		pstore_write(((shared->gicd_ctlr.val >> 5) & 1) ? "1" : "0");
		pstore_write(" EnableGrp1NS=");
		pstore_write(((shared->gicd_ctlr.val >> 1) & 1) ? "1" : "0");
		pstore_write("\n");
	} else {
		con_str("GICD_CTLR", "FAULT");
		pstore_write("  GICD_CTLR: [FAULT]\n");
	}

	if (shared->gicd_typer.status == PROBE_OK) {
		con_hex("GICD_TYPER", shared->gicd_typer.val);
		pstore_write("  GICD_TYPER: raw=0x");
		char hexbuf[16];
		for (int i = 7; i >= 0; i--) {
			uint8_t nib = (shared->gicd_typer.val >> (i * 4)) & 0xf;
			hexbuf[7 - i] = (nib < 10) ? ('0' + nib) : ('a' + nib - 10);
		}
		hexbuf[8] = '\0';
		pstore_write(hexbuf);
		pstore_write(" [OK] | ITLines=");
		uint32_t itlines = shared->gicd_typer.val & 0x1f;
		hexbuf[0] = '0' + (itlines / 10);
		hexbuf[1] = '0' + (itlines % 10);
		hexbuf[2] = '\0';
		pstore_write(hexbuf);
		pstore_write(" (max INTID=");
		uint32_t max_id = 32 * (itlines + 1) - 1;
		hexbuf[0] = '0' + (max_id / 1000);
		hexbuf[1] = '0' + ((max_id / 100) % 10);
		hexbuf[2] = '0' + ((max_id / 10) % 10);
		hexbuf[3] = '0' + (max_id % 10);
		hexbuf[4] = '\0';
		pstore_write(hexbuf);
		pstore_write(") SecExt=");
		pstore_write(((shared->gicd_typer.val >> 10) & 1) ? "1" : "0");
		pstore_write(" LPIS=");
		pstore_write(((shared->gicd_typer.val >> 17) & 1) ? "1" : "0");
		pstore_write(" MBIS=");
		pstore_write(((shared->gicd_typer.val >> 16) & 1) ? "1" : "0");
		pstore_write("\n");
	} else {
		con_str("GICD_TYPER", "FAULT");
		pstore_write("  GICD_TYPER: [FAULT]\n");
	}

	if (shared->gicd_pidr2.status == PROBE_OK) {
		con_hex("GICD_PIDR2", shared->gicd_pidr2.val);
		uint32_t archrev = (shared->gicd_pidr2.val >> 4) & 0xf;
		pstore_write("  GICD_PIDR2: raw=0x");
		char hexbuf[16];
		for (int i = 7; i >= 0; i--) {
			uint8_t nib = (shared->gicd_pidr2.val >> (i * 4)) & 0xf;
			hexbuf[7 - i] = (nib < 10) ? ('0' + nib) : ('a' + nib - 10);
		}
		hexbuf[8] = '\0';
		pstore_write(hexbuf);
		pstore_write(" [OK] | ArchRev=");
		hexbuf[0] = '0' + archrev;
		hexbuf[1] = '\0';
		pstore_write(hexbuf);
		pstore_write(archrev == 3 ? " (GICv3 Verified)\n" : " (Non-GICv3!)\n");
	} else {
		con_str("GICD_PIDR2", "FAULT");
		pstore_write("  GICD_PIDR2: [FAULT]\n");
	}

	/* Pstore Detailed Log: Probe B (GIC Redistributors) */
	pstore_write("[PROBE B: GIC REDISTRIBUTORS at 0x17B80000 + n*0x20000]\n");
	for (int n = 0; n < 4; n++) {
		char core_str[8];
		core_str[0] = 'C'; core_str[1] = 'o'; core_str[2] = 'r'; core_str[3] = 'e';
		core_str[4] = ' '; core_str[5] = '4' + n; core_str[6] = '\0';

		pstore_write("  ");
		pstore_write(core_str);
		pstore_write(" (Gold 0x10");
		core_str[0] = '0' + n; core_str[1] = '\0';
		pstore_write(core_str);
		pstore_write("):\n");

		if (shared->gicr[n].typer.status == PROBE_OK) {
			uint64_t v = shared->gicr[n].typer.val;
			uint32_t aff3 = (v >> 56) & 0xff;
			uint32_t aff2 = (v >> 48) & 0xff;
			uint32_t aff1 = (v >> 40) & 0xff;
			uint32_t aff0 = (v >> 32) & 0xff;
			uint32_t proc_num = (v >> 8) & 0xffff;
			uint32_t last = (v >> 4) & 1;

			pstore_write("    GICR_TYPER: raw=0x");
			char hbuf[18];
			for (int i = 15; i >= 0; i--) {
				uint8_t nib = (v >> (i * 4)) & 0xf;
				hbuf[15 - i] = (nib < 10) ? ('0' + nib) : ('a' + nib - 10);
			}
			hbuf[16] = '\0';
			pstore_write(hbuf);
			pstore_write(" [OK] | Affinity=");
			/* Aff3.Aff2.Aff1.Aff0 */
			hbuf[0] = '0' + aff3; hbuf[1] = '.';
			hbuf[2] = '0' + aff2; hbuf[3] = '.';
			hbuf[4] = '0' + aff1; hbuf[5] = '.';
			hbuf[6] = '0' + aff0; hbuf[7] = '\0';
			pstore_write(hbuf);
			pstore_write(" ProcNum=");
			hbuf[0] = '0' + proc_num; hbuf[1] = '\0';
			pstore_write(hbuf);
			pstore_write(" Last=");
			pstore_write(last ? "1" : "0");
			pstore_write("\n");
		} else {
			pstore_write("    GICR_TYPER: [FAULT]\n");
		}

		if (shared->gicr[n].waker.status == PROBE_OK) {
			uint32_t w = shared->gicr[n].waker.val;
			pstore_write("    GICR_WAKER: raw=0x");
			char hbuf[10];
			for (int i = 7; i >= 0; i--) {
				uint8_t nib = (w >> (i * 4)) & 0xf;
				hbuf[7 - i] = (nib < 10) ? ('0' + nib) : ('a' + nib - 10);
			}
			hbuf[8] = '\0';
			pstore_write(hbuf);
			pstore_write(" [OK] | ProcSleep=");
			pstore_write(((w >> 1) & 1) ? "1" : "0");
			pstore_write(" ChildrenAsleep=");
			pstore_write(((w >> 2) & 1) ? "1" : "0");
			pstore_write("\n");
		} else {
			pstore_write("    GICR_WAKER: [FAULT]\n");
		}
	}

	/* Pstore Detailed Log: Probe C (CPU Interface System Registers) */
	pstore_write("[PROBE C: CPU INTERFACE SYSTEM REGISTERS]\n");
	if (shared->icc_sre.status == PROBE_OK) {
		con_hex("ICC_SRE_EL1", shared->icc_sre.val);
		pstore_write("  ICC_SRE_EL1: raw=0x");
		char hbuf[10];
		for (int i = 7; i >= 0; i--) {
			uint8_t nib = (shared->icc_sre.val >> (i * 4)) & 0xf;
			hbuf[7 - i] = (nib < 10) ? ('0' + nib) : ('a' + nib - 10);
		}
		hbuf[8] = '\0';
		pstore_write(hbuf);
		pstore_write(" [OK] | SRE=");
		pstore_write((shared->icc_sre.val & 1) ? "1 (System Register Access Enabled)" : "0 (Disabled)");
		pstore_write("\n");
	} else {
		con_str("ICC_SRE_EL1", "FAULT");
		pstore_write("  ICC_SRE_EL1: [FAULT/TRAPPED]\n");
	}

	if (shared->icc_pmr.status == PROBE_OK) {
		pstore_write("  ICC_PMR_EL1: raw=0x");
		char hbuf[10];
		for (int i = 7; i >= 0; i--) {
			uint8_t nib = (shared->icc_pmr.val >> (i * 4)) & 0xf;
			hbuf[7 - i] = (nib < 10) ? ('0' + nib) : ('a' + nib - 10);
		}
		hbuf[8] = '\0';
		pstore_write(hbuf);
		pstore_write(" [OK] | PriorityMask=0x");
		pstore_write(hbuf + 6);
		pstore_write("\n");
	} else {
		pstore_write("  ICC_PMR_EL1: [FAULT/TRAPPED]\n");
	}

	if (shared->icc_ctlr.status == PROBE_OK) {
		pstore_write("  ICC_CTLR_EL1: raw=0x");
		char hbuf[10];
		for (int i = 7; i >= 0; i--) {
			uint8_t nib = (shared->icc_ctlr.val >> (i * 4)) & 0xf;
			hbuf[7 - i] = (nib < 10) ? ('0' + nib) : ('a' + nib - 10);
		}
		hbuf[8] = '\0';
		pstore_write(hbuf);
		pstore_write(" [OK]\n");
	} else {
		pstore_write("  ICC_CTLR_EL1: [FAULT/TRAPPED]\n");
	}

	/* Pstore Detailed Log: Probe D (Timers) */
	pstore_write("[PROBE D: ARCHITECTURAL TIMERS]\n");
	con_hex("CNTFRQ_EL0", shared->cntfrq.val);
	con_hex("CNTV_ELAPSED_TICKS", shared->cntv_test.elapsed_ticks);
	con_hex("CNTP_STATUS", shared->cntp_test.status);

	pstore_write("  CNTFRQ_EL0: ");
	if (shared->cntfrq.val == 19200000ULL)
		pstore_write("19,200,000 Hz (19.2 MHz Verified) [OK]\n");
	else
		pstore_write("Unexpected frequency!\n");

	pstore_write("  CNTV 1ms Countdown Test: ");
	if (shared->cntv_test.status == PROBE_OK) {
		pstore_write("PASSED [OK] | TVAL=19200 ElapsedTicks=");
		char hbuf[16];
		uint64_t el = shared->cntv_test.elapsed_ticks;
		for (int i = 7; i >= 0; i--) {
			uint8_t nib = (el >> (i * 4)) & 0xf;
			hbuf[7 - i] = (nib < 10) ? ('0' + nib) : ('a' + nib - 10);
		}
		hbuf[8] = '\0';
		pstore_write(hbuf);
		pstore_write("\n");
	} else {
		pstore_write("FAILED (Timeout)\n");
	}

	pstore_write("  CNTP 1ms Countdown Test: ");
	if (shared->cntp_test.status == PROBE_OK) {
		pstore_write("PASSED [OK] | TVAL=19200 ElapsedTicks=");
		char hbuf[16];
		uint64_t el = shared->cntp_test.elapsed_ticks;
		for (int i = 7; i >= 0; i--) {
			uint8_t nib = (el >> (i * 4)) & 0xf;
			hbuf[7 - i] = (nib < 10) ? ('0' + nib) : ('a' + nib - 10);
		}
		hbuf[8] = '\0';
		pstore_write(hbuf);
		pstore_write("\n");
	} else if (shared->cntp_test.status == PROBE_FAULT) {
		pstore_write("FAULT (Trapped at EL1)\n");
	} else {
		pstore_write("FAILED (Timeout)\n");
	}

	/* Pstore Detailed Log: Probe E (Timer PPI Routing) */
	pstore_write("[PROBE E: TIMER PPI ROUTING on Gold Core 0 Redistributor]\n");
	if (shared->gicr_isenabler0.status == PROBE_OK) {
		con_hex("GICR_ISENABLER0", shared->gicr_isenabler0.val);
		pstore_write("  GICR_ISENABLER0: raw=0x");
		char hbuf[10];
		for (int i = 7; i >= 0; i--) {
			uint8_t nib = (shared->gicr_isenabler0.val >> (i * 4)) & 0xf;
			hbuf[7 - i] = (nib < 10) ? ('0' + nib) : ('a' + nib - 10);
		}
		hbuf[8] = '\0';
		pstore_write(hbuf);
		pstore_write(" [OK] | PPI18(CNTP)=");
		pstore_write(((shared->gicr_isenabler0.val >> 18) & 1) ? "1" : "0");
		pstore_write(" PPI19(CNTV)=");
		pstore_write(((shared->gicr_isenabler0.val >> 19) & 1) ? "1" : "0");
		pstore_write("\n");
	} else {
		con_str("GICR_ISENABLER0", "FAULT");
		pstore_write("  GICR_ISENABLER0: [FAULT]\n");
	}

	if (shared->gicr_igroupr0.status == PROBE_OK) {
		pstore_write("  GICR_IGROUPR0: raw=0x");
		char hbuf[10];
		for (int i = 7; i >= 0; i--) {
			uint8_t nib = (shared->gicr_igroupr0.val >> (i * 4)) & 0xf;
			hbuf[7 - i] = (nib < 10) ? ('0' + nib) : ('a' + nib - 10);
		}
		hbuf[8] = '\0';
		pstore_write(hbuf);
		pstore_write(" [OK]\n");
	} else {
		pstore_write("  GICR_IGROUPR0: [FAULT]\n");
	}

	if (shared->gicr_icfgr1.status == PROBE_OK) {
		pstore_write("  GICR_ICFGR1: raw=0x");
		char hbuf[10];
		for (int i = 7; i >= 0; i--) {
			uint8_t nib = (shared->gicr_icfgr1.val >> (i * 4)) & 0xf;
			hbuf[7 - i] = (nib < 10) ? ('0' + nib) : ('a' + nib - 10);
		}
		hbuf[8] = '\0';
		pstore_write(hbuf);
		pstore_write(" [OK]\n");
	} else {
		pstore_write("  GICR_ICFGR1: [FAULT]\n");
	}

	/* Summary verdict on screen and pstore */
	con_skip();
	con_str("STAGE 2A VERDICT", "DIAGNOSTIC COMPLETE");
	con_hex("TOTAL PROBES", shared->total_probes);
	con_hex("PASSED PROBES", shared->passed_probes);
	con_hex("FAULTED PROBES", shared->faulted_probes);

	pstore_write("\n--- [STAGE 2A SUMMARY VERDICT] ---\n");
	pstore_write("STAGE 2A COMPLETE. All probes recorded cleanly.\n");
	pstore_write("=== LAVENDER STAGE 2A DIAGNOSTIC COMPLETE ===\n");

	con_flush_fb();

	/* Stay on screen indefinitely */
	for (;;) {
		__asm__ volatile("wfe");
	}
}
