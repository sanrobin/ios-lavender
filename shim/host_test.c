/* Render the Stage 0 console layout and test pattern on the host:
 * gcc -O1 -Wall -o out/host_test console.c host_test.c && ./out/host_test
 * Output: out/host.ppm (1080x2340 PPM image)
 */
#include <stdio.h>
#include "console.h"

static uint8_t host_fb[FB_H * FB_STRIDE_4BPP];

/* Mock pstore buffers for host testing */
static uint8_t mock_pstore[0x400000];

int main(void)
{
	con_fb_base = host_fb;
	con_init(4);
	con_clear(DARK_BG);
	con_draw_test_pattern();

	con_str("STAGE 0", "LAVENDER HARDWARE DIAGNOSTIC");
	con_str("STATUS", "MMU OFF, EL1, BARE METAL AARCH64");
	con_skip();
	con_hex("ENTRY PC", 0x80080000);
	con_hex2("HANDOFF", "x0", 0x80000100, "x1", 0x00000000);
	con_hex2("HANDOFF", "x2", 0x00000000, "x3", 0x00000000);
	con_hex2("CPU EL/D", "EL", 1, "DAIF", 0x3c0);
	con_hex2("CPU CTRL", "SCTLR", 0x00050838, "MPIDR", 0x80000000);
	con_hex2("CPU ID", "MIDR", 0x510f2111, "TGran16", 0);
	con_hex2("CPU ISAR", "ISAR0", 0x00011120, "ISAR1", 0x00010001);
	con_skip();
	con_str("FDT", "VALID FDT MAGIC (0xd00dfeed)");
	con_hex2("INITRD", "start", 0x81000000, "end", 0x82080000);
	con_hex2("FDT MEM", "base", 0x80000000, "size", 0x80000000);
	con_hex2("RSV MEM", "base", 0x85600000, "size", 0x00100000);
	con_hex2("RSV MEM", "base", 0x9d400000, "size", 0x02300000);
	con_hex2("RSV MEM", "base", 0xa0000000, "size", 0x00400000);
	con_skip();
	con_str("MEM 0x80000100", "");
	con_str("  +00:", "D00DFEED 0007DA46 00000038 00078A14");
	con_str("  +10:", "00000028 00000011 00000010 00000000");
	con_skip();
	con_str("STAGE 0", "COMPLETE - CAPTURE PHOTO - HOLD POWER TO REBOOT");

	FILE *f = fopen("out/host.ppm", "wb");
	if (!f) {
		perror("fopen");
		return 1;
	}
	fprintf(f, "P6 %d %d 255\n", FB_W, FB_H);
	for (int y = 0; y < FB_H; y++) {
		for (int x = 0; x < FB_W; x++) {
			uint32_t px = *(uint32_t *)(host_fb + y * FB_STRIDE_4BPP + x * 4);
			unsigned char rgb[3] = {
				(unsigned char)((px >> 16) & 0xff),
				(unsigned char)((px >> 8) & 0xff),
				(unsigned char)(px & 0xff)
			};
			fwrite(rgb, 1, 3, f);
		}
	}
	fclose(f);
	printf("Rendered 1080x2340 Stage 0 layout -> out/host.ppm\n");
	return 0;
}
