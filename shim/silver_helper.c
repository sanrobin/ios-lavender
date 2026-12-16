/*
 * Silver helpers (lavender). The Kryo 260 Silver cores have no 16 KB
 * granule, so XNU never runs on them. After Gold 0x100 is started, Silver 0
 * stays in the loader, starts Silver 1-3 with PSCI CPU_ON and all four serve
 * a mailbox at SILVERBOX_PA (loader memory below XNU, mapped non-cacheable
 * here and as device memory by XNU).
 *
 * Job (SweetFramebuffer): copy a frame from a cached, physically contiguous
 * shadow buffer in XNU memory into the scanned-out splash framebuffer. Each
 * helper k < parts copies its strip of rows, then sets done[k] = req.
 *
 * MMU: 4 KB granule identity map, T0SZ 32 (4 GiB). Only what the helpers
 * touch is mapped: the loader (WB), the splash region (NC) and XNU's DRAM
 * 0xa4000000-0xffffffff (WB, outer shareable like XNU), so there are no
 * speculative fetches into the modem/TZ carveouts. Table walks are
 * non-cacheable (the tables are written with the MMU off).
 */
#include <stdint.h>
#include "silverbox.h"

#define rsr(r) ({ uint64_t _v; __asm__ volatile("mrs %0, " r : "=r"(_v)); _v; })
#define wsr(r, v) __asm__ volatile("msr " r ", %0" : : "r"((uint64_t)(v)))

extern char _head[], _end[];
extern char silver_entry[];
extern char silver_vectors[];
int64_t psci_cpu_on(uint64_t target, uint64_t entry, uint64_t context);

#define BLK_VALID	(1ull << 0)
#define TBL		(3ull)
#define ATTR(i)		((uint64_t)(i) << 2)
#define SH_OUTER	(2ull << 8)
#define AF		(1ull << 10)
#define PXN		(1ull << 53)
#define UXN		(1ull << 54)
/* MAIR: 0 device-nGnRnE, 1 device-nGnRE, 2 normal NC, 3 normal WBWA */
#define MAIR_VAL	0x00000000ff440400ull
#define BLK_WB		(BLK_VALID | ATTR(3) | SH_OUTER | AF | UXN)
#define BLK_NC		(BLK_VALID | ATTR(2) | AF | PXN | UXN)

static uint64_t l1[512] __attribute__((aligned(4096)));
static uint64_t l2_80[512] __attribute__((aligned(4096)));	/* 0x80000000-0xbfffffff */
uint8_t silver_stacks[4][0x2000] __attribute__((aligned(16)));

static volatile struct silverbox *const box = (volatile struct silverbox *)SILVERBOX_PA;

static void build_tables(void)
{
	for (int i = 0; i < 512; i++)
		l2_80[i] = 0;
	/* loader: 0x80000000-0x801fffff; mailbox block 0x80200000 NC */
	l2_80[0] = 0x80000000ull | (BLK_WB & ~UXN);
	l2_80[1] = SILVERBOX_PA | BLK_NC;
	/* splash framebuffer only (NC can be read speculatively: not the rest of the region) */
	for (uint64_t pa = 0x9d400000ull; pa < SILVERBOX_FB_END; pa += 0x200000)
		l2_80[(pa - 0x80000000ull) >> 21] = pa | BLK_NC;
	/* XNU DRAM */
	for (uint64_t pa = 0xa4000000ull; pa < 0xc0000000ull; pa += 0x200000)
		l2_80[(pa - 0x80000000ull) >> 21] = pa | BLK_WB | PXN;
	l1[0] = l1[1] = 0;
	l1[2] = (uint64_t)(uintptr_t)l2_80 | TBL;
	l1[3] = 0xc0000000ull | BLK_WB | PXN;
	__asm__ volatile("dsb sy" ::: "memory");
}

static void mmu_on(void)
{
	wsr("mair_el1", MAIR_VAL);
	/* T0SZ 32, walks NC (IRGN0/ORGN0 0), TG0 4K, EPD1, IPS 40-bit */
	wsr("tcr_el1", 32ull | (1ull << 23) | (2ull << 32));
	wsr("ttbr0_el1", (uint64_t)(uintptr_t)l1);
	__asm__ volatile("dsb sy; tlbi vmalle1; dsb sy; ic iallu; dsb sy; isb" ::: "memory");
	uint64_t sctlr = rsr("sctlr_el1");
	sctlr &= ~(1ull << 1);				/* A: no alignment faults */
	sctlr |= (1ull << 0) | (1ull << 2) | (1ull << 12);	/* M, C, I */
	wsr("sctlr_el1", sctlr);
	__asm__ volatile("isb" ::: "memory");
}

/* With the MMU off nothing allocated in the cache: drop stale clean lines
 * (from before ABL jumped here) for the loader image before turning it on. */
static void inval_loader(void)
{
	uint64_t ctr = rsr("ctr_el0");
	uint64_t line = 4ull << ((ctr >> 16) & 0xf);
	for (uintptr_t a = (uintptr_t)_head & ~(line - 1); a < (uintptr_t)_end; a += line)
		__asm__ volatile("dc ivac, %0" : : "r"(a) : "memory");
	__asm__ volatile("dsb sy" ::: "memory");
}

static void copy_rows(uint64_t src, uint64_t dst, uint32_t sstride, uint32_t dstride,
    uint32_t bytes, uint32_t first, uint32_t count)
{
	for (uint32_t y = first; y < first + count; y++) {
		const volatile uint64_t *s = (const volatile uint64_t *)(uintptr_t)(src + (uint64_t)y * sstride);
		volatile uint64_t *d = (volatile uint64_t *)(uintptr_t)(dst + (uint64_t)y * dstride);
		uint32_t n = bytes / 8, i = 0;
		for (; i + 8 <= n; i += 8) {
			uint64_t a0 = s[i], a1 = s[i + 1], a2 = s[i + 2], a3 = s[i + 3];
			uint64_t a4 = s[i + 4], a5 = s[i + 5], a6 = s[i + 6], a7 = s[i + 7];
			d[i] = a0; d[i + 1] = a1; d[i + 2] = a2; d[i + 3] = a3;
			d[i + 4] = a4; d[i + 5] = a5; d[i + 6] = a6; d[i + 7] = a7;
		}
		for (; i < n; i++)
			d[i] = s[i];
	}
}

static int job_ok(uint64_t src, uint64_t dst, uint32_t ss, uint32_t ds, uint32_t bytes, uint32_t rows)
{
	uint64_t send = src + (uint64_t)(rows ? rows - 1 : 0) * ss + bytes;
	uint64_t dend = dst + (uint64_t)(rows ? rows - 1 : 0) * ds + bytes;
	return rows && bytes && !(bytes & 7) && !(src & 7) && !(dst & 7) && !(ss & 7) && !(ds & 7) &&
	    bytes <= ss && bytes <= ds &&
	    src >= 0xa4000000ull && send <= 0x100000000ull &&
	    dst >= 0x9d400000ull && dend <= SILVERBOX_FB_END;
}

__attribute__((noreturn)) static void serve(uint32_t k)
{
	uint64_t done = box->done[k];
	for (;;) {
		__asm__ volatile("wfe" ::: "memory");
		box->heartbeat[k] = box->heartbeat[k] + 1;
		uint64_t req = box->req;
		if (req == done)
			continue;
		__asm__ volatile("dmb sy" ::: "memory");
		uint64_t parts = box->parts, src = box->src_pa, dst = box->dst_pa;
		uint32_t ss = box->src_stride, ds = box->dst_stride, bytes = box->row_bytes, rows = box->rows;
		if (parts > SILVERBOX_MAX)
			parts = SILVERBOX_MAX;
		if (k < parts) {
			if (job_ok(src, dst, ss, ds, bytes, rows)) {
				uint32_t first = (uint32_t)(rows * k / parts), last = (uint32_t)(rows * (k + 1) / parts);
				uint64_t t0 = rsr("cntvct_el0");
				copy_rows(src, dst, ss, ds, bytes, first, last - first);
				__asm__ volatile("dsb sy" ::: "memory");
				box->ticks[k] = rsr("cntvct_el0") - t0;
				box->jobs[k] = box->jobs[k] + 1;
			} else {
				box->bad = box->bad + 1;
			}
		}
		__asm__ volatile("dsb sy" ::: "memory");
		box->done[k] = done = req;
		__asm__ volatile("dsb sy; sev" ::: "memory");
	}
}

/* Silver 1-3 from PSCI CPU_ON (silver_entry in start_xnu.S set the stack). */
static uint32_t helper_mode;

__attribute__((noreturn)) void silver_helper_main(uint64_t k)
{
	wsr("vbar_el1", (uint64_t)(uintptr_t)silver_vectors);	/* faults -> box->fault[k], park */
	__asm__ volatile("isb" ::: "memory");
	if (helper_mode & 2)
		mmu_on();
	wsr("cntkctl_el1", (rsr("cntkctl_el1") & ~0xf4ull) | (1ull << 2) | (13ull << 4));	/* event stream ~0.85 ms */
	serve((uint32_t)k);
}

/* Silver 0, after Gold 0x100 is running. Never returns. */
__attribute__((noreturn)) void silver_helpers_start(uint32_t mode)
{
	helper_mode = mode;
	volatile uint64_t *w = (volatile uint64_t *)box;
	for (unsigned i = 0; i < sizeof(struct silverbox) / 8; i++)
		w[i] = 0;
	build_tables();
	inval_loader();		/* before any helper turns its cache on */
	box->psci[0] = 0;
	uint32_t n = 1;
	for (uint64_t k = 1; k < SILVERBOX_MAX && (mode & 1); k++) {
		int64_t r = psci_cpu_on(k, (uintptr_t)silver_entry, k);
		box->psci[k] = (uint64_t)r;
		if (r == 0)
			n++;
	}
	box->helpers = n;
	box->pad = mode;
	box->version = SILVERBOX_VERSION;
	__asm__ volatile("dsb sy" ::: "memory");
	box->magic = SILVERBOX_MAGIC;
	__asm__ volatile("dsb sy" ::: "memory");
	silver_helper_main(0);
}
