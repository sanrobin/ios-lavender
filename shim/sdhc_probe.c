/*
 * Lavender SD/eMMC probe (Silver, MMU off, before XNU). It reads only: GCC
 * clock branch state for SDCC1 (eMMC, 0x0c0c4000) and SDCC2 (microSD,
 * 0x0c084000), the SDHCI standard registers of a controller whose AHB and
 * APPS clocks are both on (an MMIO read with the clock off can stall the
 * core, as boots 1-20 did), and PM660L LDO2/LDO5 (SD vdd-io / vdd) through
 * SPMI arbiter observer read commands. Offsets: Linux gcc-sdm660.c and
 * spmi-pmic-arb.c; live DT: sdhci@c0c4000, sdhci@c084000, spmi@800f000.
 */
#include <stdint.h>
#include "console.h"

static inline uint32_t rd32(uintptr_t a) { return *(volatile uint32_t *)a; }
static inline void wr32(uintptr_t a, uint32_t v) { *(volatile uint32_t *)a = v; }

#define GCC		0x00100000UL
#define CBCR_OFF	(1u << 31)	/* branch CLK_OFF */

#define SPMI_CORE	0x0800f000UL
#define SPMI_OBS	0x09400000UL

static uint64_t ticks(void)
{
	uint64_t v;
	__asm__ volatile("isb; mrs %0, cntpct_el0" : "=r"(v));
	return v;
}

static int clk_on(uint32_t cbcr)
{
	return !(rd32(GCC + cbcr) & CBCR_OFF);
}

static void sdhc_regs(const char *name, uintptr_t hc, uint32_t ahb, uint32_t apps)
{
	uint32_t a = rd32(GCC + ahb), p = rd32(GCC + apps);
	con_hex2(name, "ahb_cbcr=", a, "apps_cbcr=", p);
	if ((a & CBCR_OFF) || (p & CBCR_OFF)) {
		con_str(name, "clock off: registers not read");
		return;
	}
	con_hex2(name, "ver=", rd32(hc + 0xfc) >> 16, "present=", rd32(hc + 0x24));
	con_hex2(name, "host/pwr=", rd32(hc + 0x28), "clk/tmo=", rd32(hc + 0x2c));
	con_hex2(name, "caps=", rd32(hc + 0x40), "caps1=", rd32(hc + 0x44));
	con_hex2(name, "intstat=", rd32(hc + 0x30), "intena=", rd32(hc + 0x34));
	con_hex2(name, "adma_lo=", rd32(hc + 0x58), "ctrl2=", rd32(hc + 0x3c));
}

#define SPMI_CNFG	0x0800a000UL
static int apid_shift = 8;	/* ppid field position in the apid table entry */

/* probe 2: dump the table instead of trusting the v2 layout blindly */
static void spmi_dump(void)
{
	int shown = 0, nonzero = 0;
	for (int apid = 0; apid < 512; apid++) {
		uint32_t v = rd32(SPMI_CORE + 0x800 + 4 * apid);
		if (!v)
			continue;
		nonzero++;
		uint32_t periph = (v >> 8) & 0xff;
		/* probe 3: every LDO-range channel (0x40-0x4f) and the SMPS/BOB ones */
		if (shown < 48 && ((periph >= 0x40 && periph <= 0x4f) || (periph >= 0xa0 && periph <= 0xa2))) {
			con_hex2("APID", "n=", apid, "v=", v);
			shown++;
		}
	}
	con_hex("APID nonzero", nonzero);
	for (int apid = 0; apid < 8; apid++)
		con_hex2("OWNER", "n=", apid, "v=", rd32(SPMI_CNFG + 0x700 + 4 * apid));
	con_hex2("CORE", "0x0=", rd32(SPMI_CORE), "0x4=", rd32(SPMI_CORE + 4));
}

static int spmi_apid(uint32_t ppid)
{
	for (int apid = 0; apid < 512; apid++) {
		uint32_t v = rd32(SPMI_CORE + 0x800 + 4 * apid);
		if (v && ((v >> apid_shift) & 0xfff) == ppid)
			return apid;
	}
	return -1;
}

/* one byte, extended register read (EXT_READL, opcode 1); -1 on failure */
static int spmi_read(uint32_t sid, uint32_t addr, uint32_t *status)
{
	int apid = spmi_apid((sid << 8) | ((addr >> 8) & 0xff));
	if (apid < 0) {
		*status = 0xdead0000;
		return -1;
	}
	uintptr_t ch = SPMI_OBS + 0x8000UL * apid;	/* ee 0 */
	wr32(ch + 0x00, (1u << 27) | ((addr & 0xff) << 4) | 0);
	uint64_t end = ticks() + 19200;			/* 1 ms */
	uint32_t st = 0;
	while (!(st = rd32(ch + 0x08)) && ticks() < end)
		;
	*status = st | ((uint32_t)apid << 16);
	if (st != 1)
		return -1;
	return rd32(ch + 0x18) & 0xff;
}

static void ldo(const char *name, uint32_t sid, uint32_t base)
{
	uint32_t st[5];
	int type = spmi_read(sid, base + 0x04, &st[0]);
	int sub = spmi_read(sid, base + 0x05, &st[1]);
	int stat = spmi_read(sid, base + 0x08, &st[2]);
	int en = spmi_read(sid, base + 0x46, &st[3]);
	int vlo = spmi_read(sid, base + 0x40, &st[4]);
	int vhi = spmi_read(sid, base + 0x41, &st[4]);
	con_hex2(name, "type/sub=", ((uint32_t)type << 8) | (uint8_t)sub, "spmi_st=", st[0]);
	con_hex2(name, "status=", (uint32_t)stat, "en_ctl=", (uint32_t)en);
	con_hex2(name, "vset=", ((uint32_t)(uint8_t)vhi << 8) | (uint8_t)vlo, "last_st=", st[4]);
}

void sdhc_probe(void)
{
	con_str("SDHC", "probe (read-only)");
	con_hex2("GCC", "sdcc2_rcg_cmd=", rd32(GCC + 0x14010), "cfg=", rd32(GCC + 0x14014));
	con_hex2("GCC", "sdcc1_rcg_cmd=", rd32(GCC + 0x1602c), "cfg=", rd32(GCC + 0x16030));
	con_hex("GCC sdcc1 ice", rd32(GCC + 0x1600c));
	sdhc_regs("SDCC1", 0x0c0c4000UL, 0x16008, 0x16004);
	sdhc_regs("SDCC2", 0x0c084000UL, 0x14008, 0x14004);
	con_hex("SPMI ver", rd32(SPMI_CORE + 0x0));
	spmi_dump();
	/* known-present peripheral first: PM660 (SID 0) REVID at 0x100 */
	uint32_t st;
	int t = spmi_read(0, 0x104, &st);
	con_hex2("REVID shift8", "type=", (uint32_t)t, "st=", st);
	if (t < 0) {
		apid_shift = 0;
		t = spmi_read(0, 0x104, &st);
		con_hex2("REVID shift0", "type=", (uint32_t)t, "st=", st);
	}
	/* PM660L regulators are on its second SID (3): probe 3 apid table */
	ldo("L2B vio", 3, 0x4100);	/* pm660l_l2: SD vdd-io */
	ldo("L5B vdd", 3, 0x4400);	/* pm660l_l5: SD vdd */
	ldo("L4B emmc", 3, 0x4300);	/* pm660l_l4: eMMC vdd (must be on) */
	ldo("L8A emmcio", 1, 0x4700);	/* pm660_l8: eMMC vdd-io (must be on) */
	(void)clk_on;
}
