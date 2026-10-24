/*
 * Stage 0 Bare-Metal Diagnostic Entry for Xiaomi Redmi Note 7 (lavender)
 *
 * Verifies:
 * 1. Bootloader handoff: actual entry PC and registers x0-x3.
 * 2. CPU execution state: CurrentEL, DAIF, SCTLR_EL1 (M & C bits), MIDR_EL1, MPIDR_EL1.
 * 3. Architecture capabilities: ID_AA64MMFR0_EL1 (TGran16), ID_AA64ISAR0/1_EL1.
 * 4. FDT parameters: /chosen initrd bounds, memory banks, reserved-memory.
 * 5. Memory slots: 64-byte hex dumps at 0x80000100, 0x80008000, 0x80080000, 0x81000000.
 * 6. Framebuffer visual calibration: RGBW bars & alignment grid.
 * 7. Debug channel: mirrors all text to ramoops persistent-ram at 0xa0000000 (2 MB console zone).
 * 8. Cache maintenance: dc civac + dsb sy to PoC after FB draws and pstore writes.
 *
 * Does NOT touch storage controllers (eMMC, SDHCI, UFS).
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

extern struct boot_info stage0_boot_info;

#define rsr(r) ({ uint64_t _v; __asm__ volatile("mrs %0, " r : "=r"(_v)); _v; })

void exc_handler(int slot, uint64_t *regs)
{
	(void)regs;
	uint64_t el = (rsr("CurrentEL") >> 2) & 3;
	con_clear(0x00800000U); /* Maroon panic screen */
	con_str("PANIC", "UNEXPECTED EARLY EXCEPTION TRAP");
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

void stage0_main(uintptr_t dtb_from_abl)
{
	(void)dtb_from_abl;

	/* 1. Initialize persistent ramoops log channel at base 0xa0000000 (2 MB) */
	pstore_init();
	pstore_write("=== LAVENDER STAGE 0 DIAGNOSTIC START ===\n");

	/* 2. Initialize console with 4 bytes-per-pixel (default) */
	con_init(4);
	con_clear(DARK_BG);

	/* 3. Draw RGBW calibration bars & alignment grid */
	con_draw_test_pattern();

	/* 4. Display Stage 0 Header */
	con_str("STAGE 0", "LAVENDER HARDWARE DIAGNOSTIC");
	con_str("STATUS", "BARE METAL AARCH64 DIAGNOSTIC");
	con_skip();

	/* 5. Bootloader Handoff & Link Address */
	con_hex("ENTRY PC", stage0_boot_info.entry_pc);
	con_hex2("HANDOFF", "x0", (uint32_t)stage0_boot_info.x0, "x1", (uint32_t)stage0_boot_info.x1);
	con_hex2("HANDOFF", "x2", (uint32_t)stage0_boot_info.x2, "x3", (uint32_t)stage0_boot_info.x3);

	/* 6. CPU Identification & Control Registers */
	uint64_t el = (rsr("CurrentEL") >> 2) & 3;
	uint64_t daif = rsr("DAIF");
	uint64_t sctlr;
	if (el == 2) {
		sctlr = rsr("SCTLR_EL2");
		con_str("REGIME", "EL2 (HYPERVISOR REGIME)");
	} else {
		sctlr = rsr("SCTLR_EL1");
		con_str("REGIME", "EL1&0 (KERNEL/USER REGIME)");
	}
	uint64_t midr = rsr("MIDR_EL1");
	uint64_t mpidr = rsr("MPIDR_EL1");
	uint64_t mmfr0 = rsr("ID_AA64MMFR0_EL1");
	uint64_t isar0 = rsr("ID_AA64ISAR0_EL1");
	uint64_t isar1 = rsr("ID_AA64ISAR1_EL1");
	uint32_t tgran16 = (uint32_t)((mmfr0 >> 20) & 0xf);

	uint32_t sctlr_m = (uint32_t)(sctlr & 1);         /* Bit 0: MMU enable */
	uint32_t sctlr_c = (uint32_t)((sctlr >> 2) & 1);  /* Bit 2: Data cache enable */

	con_hex2("CPU EL/D", "EL", (uint32_t)el, "DAIF", (uint32_t)daif);
	con_hex2("CPU CTRL", (el == 2) ? "SCTLR_EL2" : "SCTLR_EL1", (uint32_t)sctlr, "MPIDR", (uint32_t)mpidr);
	con_hex2("SCTLR BITS", "M (MMU)", sctlr_m, "C (Cache)", sctlr_c);
	if (sctlr_m || sctlr_c) {
		con_str("WARNING", "MMU/CACHE ON AT ENTRY - MAINTAINING BY VA");
	}
	con_hex2("CPU ID", "MIDR", (uint32_t)midr, "TGran16", tgran16);
	con_hex2("CPU ISAR", "ISAR0", (uint32_t)isar0, "ISAR1", (uint32_t)isar1);
	con_skip();

	/* 7. Flattened Device Tree Inspection */
	if (fdt_is_valid(stage0_boot_info.x0)) {
		con_str("FDT", "VALID FDT MAGIC (0xd00dfeed)");
		uint64_t initrd_start = 0, initrd_end = 0;
		if (fdt_chosen_initrd(stage0_boot_info.x0, &initrd_start, &initrd_end)) {
			con_hex2("INITRD", "start", (uint32_t)initrd_start, "end", (uint32_t)initrd_end);
		} else {
			con_str("INITRD", "NONE FOUND IN /chosen");
		}
		fdt_dump_memory(stage0_boot_info.x0);
		fdt_dump_reserved_mem(stage0_boot_info.x0);
	} else {
		con_str("FDT", "NO FDT MAGIC AT X0");
	}
	con_skip();

	/* 8. Hex-dump 64 bytes at key memory slots */
	con_hexdump_64("MEM 0x80000100 (TAGS)", 0x80000100UL);
	con_hexdump_64("MEM 0x80008000 (KERN)", 0x80008000UL);
	con_hexdump_64("MEM 0x80080000 (TEXT)", 0x80080000UL);
	con_hexdump_64("MEM 0x81000000 (RAMD)", 0x81000000UL);

	con_skip();
	con_str("STAGE 0", "COMPLETE - CAPTURE PHOTO - HOLD POWER TO REBOOT");
	pstore_write("=== LAVENDER STAGE 0 DIAGNOSTIC COMPLETE ===\n");

	/* 9. Final whole-screen cache flush to PoC */
	con_flush_fb();

	/* 10. Halt safely in low-power wait loop */
	for (;;) {
		__asm__ volatile("wfe");
	}
}
