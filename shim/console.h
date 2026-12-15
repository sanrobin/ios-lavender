#pragma once
#include <stdint.h>

#define FB_BASE		0x9d400000UL	/* cont_splash_mem reserved-memory carveout */
#define FB_W		1080
#define FB_H		2340
#define FB_STRIDE_4BPP	(FB_W * 4)	/* 4320 bytes */
#define FB_STRIDE_3BPP	(FB_W * 3)	/* 3240 bytes */
#define FB_STRIDE	FB_STRIDE_4BPP	/* loader.c boot_args Video.v_rowBytes */

#define RED		0x00ff0000U
#define GREEN		0x0000ff00U
#define BLUE		0x000000ffU
#define WHITE		0x00ffffffU
#define YELLOW		0x00ffff00U
#define CYAN		0x0000ffffU
#define MAGENTA		0x00ff00ffU
#define BLACK		0x00000000U
#define DARK_BG		0x000d1117U
#define GRAY		0x00888888U

/* Ramoops persistent-ram parameters for lavender */
#define PSTORE_BASE	0xa0000000UL	/* CONSOLE zone starts at base of ramoops */
#define PSTORE_SIZE	0x00200000UL	/* 2 MB console zone (matches recovery kernel) */
#define PSTORE_CAPACITY	(PSTORE_SIZE - 12UL) /* Header takes 12 bytes */

#define MAX_COLS	43
#define MAX_ROWS	40

extern int con_bpp;
extern volatile uint8_t *con_fb_base;

void con_init(int bpp);
void con_clear(uint32_t bg);
void con_clear_text(void);
void con_page(uint32_t delay_ms);
void con_check_page(void);
void con_skip(void);
void con_str(const char *label, const char *s);
void con_hex(const char *label, uint64_t v);
void con_hex64(const char *label, uint64_t v);
void con_hex32(const char *label, uint32_t v);
void con_hex2(const char *label, const char *a, uint64_t va, const char *b, uint64_t vb);
void con_draw_test_pattern(void);
void con_hexdump_64(const char *label, uintptr_t addr);
void con_flush_fb(void);

/* Cache maintenance */
void clean_and_invalidate_range(uintptr_t start, uintptr_t end);

/* Ramoops / pstore mirroring functions */
void pstore_init(void);
void pstore_write(const char *s);
uint32_t pstore_length(void);
volatile uint8_t *pstore_data(void);
