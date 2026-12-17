/* Mailbox between XNU (Gold) and the Silver helpers (silver_helper.c). Keep
 * in step with the copy in SweetFramebuffer.cpp (xnu patch 0165). */
#ifndef SILVERBOX_H
#define SILVERBOX_H
#include <stdint.h>

#define SILVERBOX_PA		0x80200000ull	/* loader memory, below XNU (boot 40-42: the splash
						 * region past the framebuffer raised SErrors) */
#define SILVERBOX_FB_END	0x9de00000ull	/* splash framebuffer 0x9d400000 + 1080x2340x4, 2 MB up */
#define SILVERBOX_MAGIC		0x534c5652u	/* 'SLVR' */
#define SILVERBOX_VERSION	3u
#define SILVERBOX_MAX		4
#define SILVERBOX_WDT_MARK	0x57440000ull	/* 'WD': this loader has the watchdog */
#define SILVERBOX_WDT_BOOT_S	240u		/* allowed until XNU's first heartbeat */

struct silverbox {
	uint32_t magic, version;		/* 0x00 */
	uint32_t helpers, pad;			/* 0x08 helpers started */
	uint64_t req;				/* 0x10 job sequence (XNU) */
	uint64_t parts;				/* 0x18 strips (XNU) */
	uint64_t src_pa, dst_pa;		/* 0x20 */
	uint32_t src_stride, dst_stride;	/* 0x30 */
	uint32_t row_bytes, rows;		/* 0x38 */
	uint64_t heartbeat[SILVERBOX_MAX];	/* 0x40 */
	uint64_t done[SILVERBOX_MAX];		/* 0x60 */
	uint64_t ticks[SILVERBOX_MAX];		/* 0x80 last strip, 19.2 MHz ticks */
	uint64_t jobs[SILVERBOX_MAX];		/* 0xa0 */
	uint64_t psci[SILVERBOX_MAX];		/* 0xc0 CPU_ON results */
	uint64_t bad;				/* 0xe0 rejected jobs */
	uint64_t xnu_beat;			/* 0xe8 XNU heartbeat (xnu 0174), once a second */
	uint32_t wdt_s;				/* 0xf0 watchdog timeout (loader, silverwdt=; 0 off) */
	uint32_t wdt_cmd;			/* 0xf4 reboot request (XNU): 1 recovery, 2 bootloader */
	uint64_t wdt_state;			/* 0xf8 SILVERBOX_WDT_MARK | armed bit 0 | fired reason << 8 */
	struct {				/* 0x100 + 0x20 * k: first exception */
		uint64_t esr, elr, far, vec;
	} fault[SILVERBOX_MAX];
};
_Static_assert(sizeof(struct silverbox) == 0x180, "silverbox layout");
#endif
