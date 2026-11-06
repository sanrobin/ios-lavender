/*
 * Stage 0c Bare-Metal Diagnostic Entry for Xiaomi Redmi Note 7 (lavender)
 *
 * Diagnostic Focus:
 * 1. 20 MB Large Ramdisk Ingestion:
 *    - Prints linux,initrd-start and linux,initrd-end from /chosen.
 *    - Verifies whether ABL accepted large 20 MB ramdisk.
 *    - Computes 32-bit checksum of first 4 KB and last 4 KB of ramdisk.
 * 2. Read-Only Scan for "ANDROID!" Magic:
 *    - Scans in 4 KB steps with aligned 8-byte reads for "ANDROID!" (0x2144494F52444E41ULL).
 *    - Confined strictly to known-free ranges:
 *        Range 1: 0x80000000 - 0x855FFFFF
 *        Range 2: 0x88F00000 - 0x8ABFFFFF
 *        Range 3: 0x95000000 - 0x9D3FFFFF
 *        Range 4: 0x9F700000 - 0x9F8FEFFF
 *    - Never touches reserved/no-map firmware regions from FDT.
 *    - Prints hit locations (capped at 16) to locate where ABL retains the downloaded
 *      boot image and where it places a large ramdisk.
 * 3. Diagnostic text rendered to framebuffer (0x9d400000) and pstore console (0xa0000000).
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

extern struct boot_info stage0c_boot_info;

#define rsr(r) ({ uint64_t _v; __asm__ volatile("mrs %0, " r : "=r"(_v)); _v; })

#define ANDROID_BOOT_MAGIC	0x2144494F52444E41ULL	/* "ANDROID!" in LE */

struct scan_range {
	char name[36];
	char bank[16];
	uint64_t start;
	uint64_t end;
};

static const struct scan_range free_ranges[] = {
	{ "RANGE 1 (0x80000000-0x855FFFFF)", "BANK 1 LOW",  0x80000000ULL,  0x855FFFFFULL },
	{ "RANGE 2 (0x88F00000-0x8ABFFFFF)", "BANK 1 MID",  0x88F00000ULL,  0x8ABFFFFFULL },
	{ "RANGE 3 (0x95000000-0x9D3FFFFF)", "BANK 1 HIGH", 0x95000000ULL,  0x9D3FFFFFULL },
	{ "RANGE 4 (0x9F700000-0x9F8FEFFF)", "BANK 1 DFPS", 0x9F700000ULL,  0x9F8FEFFFULL },
	{ "RANGE 5 (0xA0400000-0xFFFFFFFF)", "BANK 1 UP",   0xA0400000ULL,  0xFFFFFFFFULL },
	{ "RANGE 6 (0x100000000-0x17E4BFFFF)", "BANK 2",    0x100000000ULL, 0x17E4BFFFFULL },
};
#define NUM_FREE_RANGES 6

static inline uint32_t calc_expected_4k_csum(uint64_t byte_offset)
{
	/*
	 * Formula for sum of 1024 32-bit words at byte_offset:
	 * Word i (i = 0..1023) has value (byte_offset + 4*i).
	 * Sum = 1024 * byte_offset + 4 * (1023 * 1024 / 2)
	 *     = (1024 * byte_offset) + 2095104
	 *     = (byte_offset << 10) + 0x1FF800
	 * Evaluated strictly from formula arithmetic without hex constants.
	 */
	uint64_t n = 1024ULL;
	uint64_t sum_i = (n - 1ULL) * n / 2ULL; /* 1023 * 1024 / 2 = 523776 */
	uint64_t total = (n * byte_offset) + (4ULL * sum_i);
	return (uint32_t)total;
}

void exc_handler(int slot, uint64_t *regs)
{
	(void)regs;
	uint64_t el = (rsr("CurrentEL") >> 2) & 3;
	con_clear(0x00800000U); /* Maroon panic screen */
	con_str("PANIC", "UNEXPECTED EXCEPTION TRAP IN STAGE 0C");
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

void stage0c_main(uintptr_t dtb_from_abl)
{
	(void)dtb_from_abl;

	/* 1. Initialize persistent ramoops log channel at base 0xa0000000 (2 MB) */
	pstore_init();
	pstore_write("=== LAVENDER STAGE 0C START ===\n");

	/* 2. Initialize console with 4 bytes-per-pixel */
	con_init(4);
	con_clear(DARK_BG);

	/* 3. Draw RGBW calibration bars & alignment grid */
	con_draw_test_pattern();

	con_str("STAGE 0C", "LAVENDER HARDWARE DIAGNOSTIC");
	con_str("PHASE", "RAMDISK INTEGRITY & BOOTIMG SCAN");
	con_skip();

	/* =========================================================================
	 * PHASE 0: Boot Arguments & Device Tree Verification
	 * ========================================================================= */
	pstore_write("[0C:0] BOOT ARGS & DTB\n");
	con_str("PHASE 0", "BOOT ARGS & DTB");
	con_hex("DTB POINTER (X0)", stage0c_boot_info.x0);
	uint32_t dtb_size = fdt_totalsize(stage0c_boot_info.x0);
	con_hex("DTB TOTAL SIZE", (uint64_t)dtb_size);
	con_skip();

	/* =========================================================================
	 * PHASE 1: Chosen Initrd Inspection & Size Verification
	 * ========================================================================= */
	pstore_write("[0C:1] CHOSEN INITRD INSPECTION\n");
	con_str("PHASE 1", "RAMDISK PLACEMENT");

	uint64_t initrd_start = 0, initrd_end = 0;
	int found_initrd = 0;

	if (fdt_is_valid(stage0c_boot_info.x0)) {
		found_initrd = fdt_chosen_initrd(stage0c_boot_info.x0, &initrd_start, &initrd_end);
	}

	if (found_initrd && initrd_end > initrd_start) {
		uint64_t initrd_size = initrd_end - initrd_start;
		con_hex2("INITRD BOUNDS", "start", initrd_start, "end", initrd_end);
		con_hex("INITRD SIZE", initrd_size);

		if (initrd_size >= 0x01300000ULL) {
			con_str("RAMDISK SIZE", "ACCEPTED (LARGE RAMDISK PLACED BY ABL)");
		} else {
			con_str("RAMDISK SIZE", "NOTICE: SIZE DIFFERS FROM EXPECTED");
		}

		/* =========================================================================
		 * PHASE 2: Checksums of First, Middle, and Last 4 KB
		 * Position-dependent pattern: word[i] = byte_offset_i
		 * Sum_{i=0..1023} (off + 4*i) = 1024 * off + 4 * (1023 * 1024 / 2)
		 * ========================================================================= */
		pstore_write("[0C:2] RAMDISK DATA INTEGRITY\n");
		con_str("PHASE 2", "RAMDISK DATA INTEGRITY");

		uint64_t off_first = 0ULL;
		uint64_t off_mid   = (initrd_size / 2) & ~4095ULL;
		uint64_t off_last  = initrd_size - 4096ULL;

		uint32_t exp_first = calc_expected_4k_csum(off_first);
		uint32_t exp_mid   = calc_expected_4k_csum(off_mid);
		uint32_t exp_last  = calc_expected_4k_csum(off_last);

		uintptr_t addr_first = (uintptr_t)(initrd_start + off_first);
		uintptr_t addr_mid   = (uintptr_t)(initrd_start + off_mid);
		uintptr_t addr_last  = (uintptr_t)(initrd_start + off_last);

		/* Invalidate range before reading */
		clean_and_invalidate_range(addr_first, addr_first + 4096);
		clean_and_invalidate_range(addr_mid, addr_mid + 4096);
		clean_and_invalidate_range(addr_last, addr_last + 4096);

		uint32_t obs_first = 0;
		volatile uint32_t *p_first = (volatile uint32_t *)addr_first;
		for (int i = 0; i < 1024; i++) {
			obs_first += p_first[i];
		}

		uint32_t obs_mid = 0;
		volatile uint32_t *p_mid = (volatile uint32_t *)addr_mid;
		for (int i = 0; i < 1024; i++) {
			obs_mid += p_mid[i];
		}

		uint32_t obs_last = 0;
		volatile uint32_t *p_last = (volatile uint32_t *)addr_last;
		for (int i = 0; i < 1024; i++) {
			obs_last += p_last[i];
		}

		con_hex2("CSUM FIRST 4KB", "exp", (uint64_t)exp_first, "obs", (uint64_t)obs_first);
		con_hex2("CSUM MID 4KB",   "exp", (uint64_t)exp_mid,   "obs", (uint64_t)obs_mid);
		con_hex2("CSUM LAST 4KB",  "exp", (uint64_t)exp_last,  "obs", (uint64_t)obs_last);

		int all_match = (obs_first == exp_first) && (obs_mid == exp_mid) && (obs_last == exp_last);
		if (all_match) {
			con_str("INTEGRITY", "VERIFIED (ALL 3 CSUMS MATCH EXPECTED)");
		} else {
			con_str("INTEGRITY", "MISMATCH (RAMDISK DATA CORRUPTED)");
		}
	} else {
		con_str("INITRD", "NO INITRD FOUND IN /chosen");
	}
	con_skip();

	/* =========================================================================
	 * PHASE 3: Read-Only Scan for "ANDROID!" Boot Image Magic
	 * ========================================================================= */
	pstore_write("[0C:3] READ-ONLY BOOTIMG SCAN (EXTENDED)\n");
	con_str("PHASE 3", "SCAN FOR 'ANDROID!' MAGIC (EXTENDED)");

	int total_hits = 0;
	const int max_hits = 32;

	for (int r = 0; r < NUM_FREE_RANGES; r++) {
		const struct scan_range *rng = &free_ranges[r];
		int range_hits = 0;

		/* Progress marker per bank / range */
		pstore_write("[0C:SCAN] START ");
		pstore_write(rng->bank);
		pstore_write(" : ");
		pstore_write(rng->name);
		pstore_write("\n");

		con_str("SCANNING", rng->name);
		con_hex2(rng->bank, "start", rng->start, "end", rng->end);

		/* 4 KB step, aligned 8-byte reads only, strictly within free range */
		for (uint64_t addr = rng->start; addr <= rng->end - 8; addr += 0x1000) {
			volatile uint64_t *p = (volatile uint64_t *)addr;
			if (*p == ANDROID_BOOT_MAGIC) {
				range_hits++;
				total_hits++;
				if (total_hits <= max_hits) {
					con_hex("HIT MAGIC", addr);
				}
			}
		}

		con_hex("RANGE HITS", (uint64_t)range_hits);
		pstore_write("[0C:SCAN] DONE ");
		pstore_write(rng->name);
		pstore_write("\n");
	}

	con_hex("TOTAL RANGES", (uint64_t)NUM_FREE_RANGES);
	con_hex("TOTAL HITS", (uint64_t)total_hits);
	if (total_hits > 0) {
		con_str("SCAN RESULT", "BOOT IMAGE BUFFER LOCATED IN RAM");
	} else {
		con_str("SCAN RESULT", "ZERO HITS IN TESTED FREE RANGES");
	}
	con_skip();

	con_str("STAGE 0C", "COMPLETE - CAPTURE PHOTO - HOLD POWER TO REBOOT");
	pstore_write("=== STAGE 0C DONE ===\n");

	/* Final full-framebuffer flush to PoC */
	con_flush_fb();

	/* Park core in wfe loop */
	for (;;) {
		__asm__ volatile("wfe");
	}
}
