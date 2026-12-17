/*
 * Lavender XNU loader (first XNU boot). Silver CPU0 comes from ABL with the
 * MMU off; xnu needs the 16K granule, which only the Kryo Gold cores have
 * (Stage 2b), so silver starts gold 0x100 with PSCI CPU_ON (proven in Stage 3)
 * and parks. Gold prepares the GICv3 like the topaz shim (shim.c test_gic /
 * gold_gicr_prepare: without it topaz xnu hung after initCPU on gold), then
 * loader.c copies the SWEETXNU payload from the ramdisk to PHYS_BASE, writes
 * the ADT and boot_args behind the kernel and jumps with DAIF masked.
 * Everything printed here also lands in pstore (console-ramoops-0).
 */
#include <stdint.h>
#include "console.h"
#include "fdt.h"
#include "loader.h"

#define GICD_BASE	0x17a00000UL	/* live.dts intc@17a00000 */
#define GICR_BASE	0x17b00000UL
#define GICR_SIZE	0x100000UL
#define GICR_PE_SIZE	0x20000UL
#define GICR_TYPER	0x08
#define GICR_WAKER	0x14
#define GICR_SGI	0x10000
#define GICR_IGROUPR0	(GICR_SGI + 0x080)
#define GICR_ISENABLER0	(GICR_SGI + 0x100)
#define GICR_IPRIORITYR	(GICR_SGI + 0x400)
#define VTIMER_INTID	19	/* live.dts timer: 3rd entry <GIC_PPI 3> */
#define PTIMER_INTID	18
#define SGI_INTID	1

#define rsr(r) ({ uint64_t _v; __asm__ volatile("mrs %0, " r : "=r"(_v)); _v; })
#define wsr(r, v) __asm__ volatile("msr " r ", %0" : : "r"((uint64_t)(v)))
static inline uint32_t rd32(uintptr_t a) { return *(volatile uint32_t *)a; }
static inline uint64_t rd64(uintptr_t a) { return *(volatile uint64_t *)a; }
static inline void wr32(uintptr_t a, uint32_t v) { *(volatile uint32_t *)a = v; }
static inline void wr8(uintptr_t a, uint8_t v) { *(volatile uint8_t *)a = v; }

extern char gold_entry[];
extern char sev_pump[];
int64_t psci_cpu_on(uint64_t target, uint64_t entry, uint64_t context);
void gold_main(void);
void xnu_main(uint64_t dtb);
void sdhc_probe(void);
void silver_helpers_start(uint32_t mode, uint32_t wdt_s) __attribute__((noreturn));

/*
 * silvermode=N in the payload cmdline (read here, before Gold may move the
 * payload): bit 0 start Silver 1-3, bit 1 MMU + caches on the helpers,
 * bit 2 run the helpers at all (0 = park Silver 0 as before). Default 7.
 */
static uint32_t cmdline_u32(uint64_t lo, const char *key, uint32_t def)
{
	const char *m = (const char *)(uintptr_t)lo;
	static const char magic[] = "SWEETXNU";
	for (int i = 0; i < 8; i++)
		if (m[i] != magic[i])
			return def;
	const char *c = m + 72;		/* struct payload cmdline (loader.c) */
	for (int i = 0; i < 1024 && c[i]; i++) {
		int j = 0;
		while (key[j] && c[i + j] == key[j])
			j++;
		if (!key[j] && (i == 0 || c[i - 1] == ' ')) {
			uint32_t v = 0;
			for (c += i + j; *c >= '0' && *c <= '9'; c++)
				v = v * 10 + (uint32_t)(*c - '0');
			return v;
		}
	}
	return def;
}

static uint32_t silver_mode(uint64_t lo)
{
	return cmdline_u32(lo, "silvermode=", 7);
}

/* silverwdt=S: Silver 0 reboots to recovery if XNU's heartbeat stops for S s (0 off). */
static uint32_t silver_wdt(uint64_t lo)
{
	return cmdline_u32(lo, "silverwdt=", 30);
}

static volatile uint64_t gold_dtb;
static volatile uint32_t silver_done;	/* console has one owner at a time */

static uintptr_t gicr_for(uint32_t aff)
{
	for (uintptr_t off = 0; off < GICR_SIZE; off += GICR_PE_SIZE) {
		uint64_t typer = rd64(GICR_BASE + off + GICR_TYPER);
		if ((uint32_t)(typer >> 32) == aff)
			return GICR_BASE + off;
		if (typer & (1 << 4))	/* Last */
			break;
	}
	return 0;
}

#ifdef SILVER_TRACE
/* Reserve rows before CPU_ON. Silver edits only these bytes after handoff,
 * leaving the append cursor and the framebuffer exclusively to Gold. */
static const char trace_row[] = "........ ........ ........ ........ ........\n";
static const unsigned trace_secs[] = {1, 5, 15, 30, 60, 120};

static void trace_hex(volatile uint8_t *dst, uint32_t value)
{
	for (int i = 7; i >= 0; i--) {
		dst[i] = "0123456789abcdef"[value & 15];
		value >>= 4;
	}
}

static void silver_trace(uint32_t offset)
{
	uintptr_t r = gicr_for(0x100);
	uint64_t start = rsr("cntvct_el0"), freq = rsr("cntfrq_el0");
	if (!r || !freq)
		return;
	for (unsigned i = 0; i < sizeof(trace_secs) / sizeof(trace_secs[0]); i++) {
		while (rsr("cntvct_el0") - start < freq * trace_secs[i])
			;
		volatile uint8_t *row = pstore_data() + offset + i * (sizeof(trace_row) - 1);
		trace_hex(row + 9, pstore_length());
		trace_hex(row + 18, rd32(r + GICR_ISENABLER0));
		trace_hex(row + 27, rd32(r + GICR_SGI + 0x200)); /* ISPENDR0 */
		trace_hex(row + 36, rd32(r + GICR_SGI + 0x300)); /* ISACTIVER0 */
		trace_hex(row, trace_secs[i]);
		__asm__ volatile("dsb sy" ::: "memory");
	}
}
#endif

#ifdef PC_TRACE
/*
 * Gold 0x100's external debug block (CoreSight: ETM 0x7c40000 is cpu@100 in
 * live.dts, debug is the +0x10000 slot = 0x7c10000). Silver samples EDPRSR
 * (0x314) and four EDPCSR reads (lo 0x0a0 then hi 0x0ac) per row, so a
 * spinning loop and a stopped core look different. Fused-off debug reads as
 * 0 or all-ones. Rows are reserved before CPU_ON like SILVER_TRACE.
 */
#define GOLD0_DBG	0x07c10000UL
static const char pc_row[] = "........ ........ ........ ........ ........ ........ ........ ........ ........ ........\n";
static const unsigned pc_secs[] = {1, 5, 15, 30, 60, 120};

static void pc_hex(volatile uint8_t *dst, uint32_t value)
{
	for (int i = 7; i >= 0; i--) {
		dst[i] = "0123456789abcdef"[value & 15];
		value >>= 4;
	}
}

static void pc_trace(uint32_t offset)
{
	uint64_t start = rsr("cntvct_el0"), freq = rsr("cntfrq_el0");
	for (unsigned i = 0; i < sizeof(pc_secs) / sizeof(pc_secs[0]); i++) {
		while (rsr("cntvct_el0") - start < freq * pc_secs[i])
			;
		volatile uint8_t *row = pstore_data() + offset + i * (sizeof(pc_row) - 1);
		pc_hex(row + 9, rd32(GOLD0_DBG + 0x314));		/* EDPRSR */
		for (int k = 0; k < 4; k++) {
			uint32_t lo = rd32(GOLD0_DBG + 0x0a0);		/* EDPCSRlo: samples */
			uint32_t hi = rd32(GOLD0_DBG + 0x0ac);		/* EDPCSRhi */
			pc_hex(row + 18 + k * 18, hi);
			pc_hex(row + 27 + k * 18, lo);
		}
		pc_hex(row, pc_secs[i]);
		__asm__ volatile("dsb sy" ::: "memory");
	}
}
#endif

/* Wake one redistributor, SGIs/PPIs to Group 1 at priority 0xa0, timers + SGI1 on. */
static void gicr_prepare(uint32_t aff)
{
	uintptr_t r = gicr_for(aff);
	if (!r) {
		con_hex("GICR MISS", aff);
		return;
	}
	uint32_t waker = rd32(r + GICR_WAKER);
	if (waker & 2) {
		wr32(r + GICR_WAKER, waker & ~2U);
		for (int i = 0; i < 100000 && (rd32(r + GICR_WAKER) & 4); i++)
			;
	}
	/*
	 * Boot 1-5: ABL leaves PPIs enabled that xnu never disables (it only
	 * sets its own enable bits); INTID 21 and 30 read pending all the time.
	 * Start from all-disabled, as Linux's GICv3 driver does.
	 */
	uint32_t en0 = rd32(r + GICR_ISENABLER0);
	wr32(r + GICR_SGI + 0x180, 0xffffffff);	/* ICENABLER0 */
	for (int i = 0; i < 100000 && (rd32(r) & (1U << 3)); i++)	/* GICR_CTLR.RWP */
		;
	wr32(r + GICR_IGROUPR0, 0xffffffff);	/* NS view: secure bits are WI */
	for (int id = 0; id < 32; id++)
		wr8(r + GICR_IPRIORITYR + id, 0xa0);
	/* only what xnu handles: the vtimer and its IPI SGI (pe_fiq.c) */
	wr32(r + GICR_ISENABLER0, (1U << VTIMER_INTID) | (1U << SGI_INTID));
	con_hex2("GICR", "aff=", aff, "en_before=", en0);
}

/*
 * Timer interrupt path probe, polled with DAIF masked (no vectors needed):
 * arm the timer 1 ms ahead, then look at the timer ISTATUS, the
 * redistributor pending bit, the CPU interface's highest pending Group 1
 * INTID, and finally acknowledge it (IAR1) and EOI. phys=0: CNTV (INTID 19),
 * phys=1: CNTP (INTID 18).
 */
static void timer_probe(int phys)
{
	uintptr_t r = gicr_for(0x100);
	uint64_t f = rsr("cntfrq_el0");
	uint64_t t0 = phys ? rsr("cntpct_el0") : rsr("cntvct_el0");
	if (phys) {
		wsr("cntp_cval_el0", t0 + f / 1000);
		wsr("cntp_ctl_el0", 1);
	} else {
		wsr("cntv_cval_el0", t0 + f / 1000);
		wsr("cntv_ctl_el0", 1);
	}
	__asm__ volatile("isb");
	uint64_t end = t0 + f / 50, now, ctl;
	do {
		now = phys ? rsr("cntpct_el0") : rsr("cntvct_el0");
	} while (now < end);
	ctl = phys ? rsr("cntp_ctl_el0") : rsr("cntv_ctl_el0");
	uint32_t pend = r ? rd32(r + GICR_SGI + 0x200) : 0;	/* ISPENDR0 */
	uint64_t hppir = rsr("S3_0_C12_C12_2");		/* ICC_HPPIR1_EL1 */
	uint64_t iar = rsr("S3_0_C12_C12_0");		/* ICC_IAR1_EL1 */
	if (phys)
		wsr("cntp_ctl_el0", 2);	/* masked, disabled */
	else
		wsr("cntv_ctl_el0", 2);
	__asm__ volatile("isb");
	if ((iar & 0xffffff) < 1020)
		wsr("S3_0_C12_C12_1", iar);			/* ICC_EOIR1_EL1 */
	__asm__ volatile("isb");
	con_hex2(phys ? "CNTP" : "CNTV", "ctl=", ctl, "pend=", pend);
	con_hex2(phys ? "CNTP" : "CNTV", "hppir=", hppir, "iar=", iar);
}

void gold_main(void)
{
	for (uint64_t i = 0; i < 100000000 && !silver_done; i++)
		;
	con_hex2("GOLD", "mpidr=", rsr("mpidr_el1"), "daif=", rsr("daif"));
	con_hex2("MMFR0", "tg16=", (rsr("id_aa64mmfr0_el1") >> 20) & 0xf, "el=", rsr("CurrentEL") >> 2);

	uint64_t sre = rsr("icc_sre_el1");
	if (!(sre & 1)) {
		wsr("icc_sre_el1", sre | 1);
		__asm__ volatile("isb");
	}
	con_hex("ICC_SRE", rsr("icc_sre_el1"));
	if (rsr("icc_sre_el1") & 1) {
		uint32_t dctlr = rd32(GICD_BASE);
		wr32(GICD_BASE, dctlr | 0x13);	/* EnableGrp1, EnableGrp1A, ARE_NS (as Linux) */
		for (int i = 0; i < 1000000 && (rd32(GICD_BASE) & (1U << 31)); i++)
			;
		con_hex2("GICD", "ctlr0=", dctlr, "ctlr=", rd32(GICD_BASE));
		/* Disable every SPI ABL left enabled (GICD_TYPER.ITLinesNumber). */
		uint32_t lines = ((rd32(GICD_BASE + 0x4) & 0x1f) + 1) * 32, spis_on = 0;
		for (uint32_t n = 1; n < lines / 32; n++) {
			uint32_t on = rd32(GICD_BASE + 0x100 + 4 * n);
			if (on) {
				con_hex2("SPI ON", "reg=", n, "mask=", on);
				spis_on++;
			}
			wr32(GICD_BASE + 0x180 + 4 * n, 0xffffffff);
		}
		for (int i = 0; i < 1000000 && (rd32(GICD_BASE) & (1U << 31)); i++)
			;
		con_hex2("SPI", "lines=", lines, "regs_on=", spis_on);
		for (uint32_t aff = 0x100; aff <= 0x103; aff++)
			gicr_prepare(aff);
		wsr("icc_ctlr_el1", rsr("icc_ctlr_el1") & ~2ULL);	/* EOImode 0 */
		wsr("icc_pmr_el1", 0xf0);
		wsr("icc_bpr1_el1", 0);
		wsr("icc_igrpen1_el1", 1);
		__asm__ volatile("isb");
	} else {
		con_str("GIC", "no sysreg interface; xnu will not get interrupts");
	}
	con_hex2("ICC", "pmr=", rsr("icc_pmr_el1"), "igrpen1=", rsr("icc_igrpen1_el1"));
	con_hex2("CNT", "frq=", rsr("cntfrq_el0"), "kctl=", rsr("cntkctl_el1"));
	timer_probe(0);
	timer_probe(1);
#ifdef SEV_PUMP
	/* WFE test (boot 11: no change): gold 0x101 sends SEV every ~1 ms. */
	con_hex("SEV PUMP", (uint64_t)psci_cpu_on(0x101, (uintptr_t)sev_pump, 0));
#endif
#ifdef HEARTBEAT_S
	/*
	 * Does something outside the normal world (watchdog bark, hypervisor)
	 * stop this core after a fixed time? Spin with DAIF masked and log a
	 * line to pstore every second; xnu only starts after the last one.
	 */
	{
		uint64_t f = rsr("cntfrq_el0"), t0 = rsr("cntvct_el0");
		for (uint64_t sec = 1; sec <= HEARTBEAT_S; sec++) {
			while (rsr("cntvct_el0") < t0 + sec * f)
				;
			con_hex2("HB", "s=", sec, "isr=", rsr("isr_el1"));
		}
	}
#endif
	con_skip();
	con_str("LOADER", loader_boot(gold_dtb));	/* returns only on error */
	for (;;)
		__asm__ volatile("wfe");
}

void xnu_main(uint64_t dtb)
{
	pstore_init();
#ifdef SILVER_TRACE
	pstore_write("SILVER samples (hex): seconds console_bytes gold_enable gold_pending gold_active\n");
	uint32_t trace_offset = pstore_length();
	for (unsigned i = 0; i < sizeof(trace_secs) / sizeof(trace_secs[0]); i++)
		pstore_write(trace_row);
#endif
#ifdef PC_TRACE
	pstore_write("GOLD PC samples (hex): seconds edprsr then 4x (pc_hi pc_lo)\n");
	uint32_t pc_offset = pstore_length();
	for (unsigned i = 0; i < sizeof(pc_secs) / sizeof(pc_secs[0]); i++)
		pstore_write(pc_row);
#endif
	con_init(4);
	con_clear(0x00202020);
	con_str("LAVENDER", "xnu loader");
	con_hex2("SILVER", "mpidr=", rsr("mpidr_el1"), "dtb=", dtb);
	uint64_t lo = 0, hi = 0;
	if (fdt_chosen_initrd(dtb, &lo, &hi))
		con_hex2("INITRD", "lo=", lo, "hi=", hi);
#ifdef SDHC_PROBE
	sdhc_probe();
#ifdef SDHC_PROBE_ONLY
	con_str("SDHC", "probe only: parked, reboot to recovery");
	for (;;)
		__asm__ volatile("wfi");
#endif
#endif
	uint32_t smode = lo ? silver_mode(lo) : 7;
	con_hex("SILVERMODE", smode);
	gold_dtb = dtb;
	__asm__ volatile("dsb sy" ::: "memory");
	int64_t r = psci_cpu_on(0x100, (uintptr_t)gold_entry, 0);
	con_hex("CPU_ON", (uint64_t)r);
	if (r != 0)
		con_str("FAIL", "gold did not start");
	__asm__ volatile("dsb sy" ::: "memory");
	silver_done = 1;
	__asm__ volatile("dsb sy; sev" ::: "memory");
#ifdef SILVER_TRACE
	if (!r)
		silver_trace(trace_offset);
#endif
#ifdef PC_TRACE
	if (!r)
		pc_trace(pc_offset);
#endif
#ifndef NO_SILVER_HELPER
	if (!r && (smode & 4))
		silver_helpers_start(smode, lo ? silver_wdt(lo) : 30);	/* Silver 0-3 serve XNU (silver_helper.c) */
#endif
	for (;;)	/* parked; gold owns the console from here */
		__asm__ volatile("wfi");
}
