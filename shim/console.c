/*
 * Stage 0 Bare-Metal Framebuffer Console & Ramoops Logger for lavender
 *
 * Supports:
 * - Configurable 4-bpp (XRGB8888, stride 4320) and 3-bpp (RGB888, stride 3240).
 * - Single 2 MB persistent-ram console zone at base 0xa0000000 (sig 'DBGC', start, size, data).
 * - Point-of-coherency cache maintenance (dc civac + dsb sy) after all FB draws and pstore writes.
 */
#include "console.h"
#include "font.h"

#define SCALE		3
#define CH_W		(8 * SCALE)
#define CH_H		(16 * SCALE)
#define MARGIN		16
#define LABEL_COLS	9
#define TEXT_START_Y	160

int con_bpp = 4;
volatile uint8_t *con_fb_base = (volatile uint8_t *)FB_BASE;
static uint32_t con_bg = DARK_BG;
static int row;

/*
 * Cache maintenance: Clean and invalidate range to Point of Coherency (PoC).
 * Uses 'dc civac' on each line and finishes with 'dsb sy'.
 */
void clean_and_invalidate_range(uintptr_t start, uintptr_t end)
{
	uint64_t ctr;
	__asm__ volatile("mrs %0, ctr_el0" : "=r"(ctr));
	uintptr_t line_size = 4UL << ((ctr >> 16) & 0xf);
	uintptr_t addr = start & ~(line_size - 1);

	while (addr < end) {
		__asm__ volatile("dc civac, %0" : : "r"(addr) : "memory");
		addr += line_size;
	}
	__asm__ volatile("dsb sy" ::: "memory");
}

/*
 * Ramoops persistent_ram_buffer layout:
 * Sits directly at base 0xa0000000 with size 0x200000 (2 MB).
 * Sized according to live recovery kernel parameters (record_size = 0).
 */
struct persistent_ram_buffer {
	uint32_t sig;	/* 0x43474244 ("DBGC") */
	uint32_t start;	/* Current write offset */
	uint32_t size;	/* Valid data length */
	uint8_t  data[];
};

#define RAM_SIG		0x43474244U	/* "DBGC" in little-endian */

uint32_t pstore_length(void)
{
	return ((volatile struct persistent_ram_buffer *)PSTORE_BASE)->size;
}

volatile uint8_t *pstore_data(void)
{
	return ((volatile struct persistent_ram_buffer *)PSTORE_BASE)->data;
}

void pstore_init(void)
{
	volatile struct persistent_ram_buffer *buf = (volatile struct persistent_ram_buffer *)PSTORE_BASE;
	buf->sig = RAM_SIG;
	buf->start = 0;
	buf->size = 0;
	clean_and_invalidate_range(PSTORE_BASE, PSTORE_BASE + 32);
}

void pstore_write(const char *s)
{
	volatile struct persistent_ram_buffer *buf = (volatile struct persistent_ram_buffer *)PSTORE_BASE;

	while (*s) {
		char ch = *s++;
		if (buf->start < PSTORE_CAPACITY) {
			buf->data[buf->start] = (uint8_t)ch;
			buf->start++;
			buf->size = buf->start;
		}
	}

	uintptr_t clean_end = (uintptr_t)&buf->data[buf->start];
	clean_and_invalidate_range(PSTORE_BASE, clean_end);
}

static inline void set_pixel(int x, int y, uint32_t color)
{
	if (x < 0 || x >= FB_W || y < 0 || y >= FB_H)
		return;

	if (con_bpp == 4) {
		volatile uint32_t *p = (volatile uint32_t *)(con_fb_base + (uintptr_t)y * FB_STRIDE_4BPP + (uintptr_t)x * 4);
		*p = color;
	} else {
		volatile uint8_t *p = con_fb_base + (uintptr_t)y * FB_STRIDE_3BPP + (uintptr_t)x * 3;
		p[0] = (uint8_t)(color & 0xff);         /* Blue */
		p[1] = (uint8_t)((color >> 8) & 0xff);  /* Green */
		p[2] = (uint8_t)((color >> 16) & 0xff); /* Red */
	}
}

void con_flush_fb(void)
{
	uintptr_t fb_size = (con_bpp == 4) ? ((uintptr_t)FB_H * FB_STRIDE_4BPP) : ((uintptr_t)FB_H * FB_STRIDE_3BPP);
	clean_and_invalidate_range((uintptr_t)con_fb_base, (uintptr_t)con_fb_base + fb_size);
}

void con_init(int bpp)
{
	con_bpp = (bpp == 3) ? 3 : 4;
}

void con_clear(uint32_t bg)
{
	con_bg = bg;
	for (int y = 0; y < FB_H; y++) {
		for (int x = 0; x < FB_W; x++) {
			set_pixel(x, y, bg);
		}
	}
	con_flush_fb();
	row = 0;
}

static void timer_delay_ms(uint32_t ms)
{
	uint64_t freq;
	__asm__ volatile("mrs %0, cntfrq_el0" : "=r"(freq));
	if (freq == 0)
		freq = 19200000ULL; /* 19.2 MHz fallback */
	uint64_t target_ticks = (freq * ms) / 1000ULL;
	uint64_t start;
	__asm__ volatile("mrs %0, cntvct_el0" : "=r"(start));
	while (1) {
		uint64_t now;
		__asm__ volatile("mrs %0, cntvct_el0" : "=r"(now));
		if ((now - start) >= target_ticks)
			break;
	}
}

void con_clear_text(void)
{
	for (int y = TEXT_START_Y; y < FB_H; y++) {
		for (int x = 0; x < FB_W; x++) {
			set_pixel(x, y, con_bg);
		}
	}
	uintptr_t stride = (con_bpp == 4) ? FB_STRIDE_4BPP : FB_STRIDE_3BPP;
	clean_and_invalidate_range((uintptr_t)con_fb_base + (uintptr_t)TEXT_START_Y * stride,
				   (uintptr_t)con_fb_base + (uintptr_t)FB_H * stride);
	row = 0;
}

void con_page(uint32_t delay_ms)
{
	uint32_t wait_ms = (delay_ms >= 8000) ? delay_ms : 8000;
	timer_delay_ms(wait_ms);
	con_clear_text();
}

void con_check_page(void)
{
	if (row >= MAX_ROWS) {
		timer_delay_ms(8000); /* At least 8-second pause before clearing page */
		con_clear_text();
	}
}

void con_draw_test_pattern(void)
{
	/* 1. Top Section (y: 0..59): 4 Solid Primary Color Bars across full width */
	for (int y = 0; y < 15; y++)
		for (int x = 0; x < FB_W; x++)
			set_pixel(x, y, RED);
	for (int y = 15; y < 30; y++)
		for (int x = 0; x < FB_W; x++)
			set_pixel(x, y, GREEN);
	for (int y = 30; y < 45; y++)
		for (int x = 0; x < FB_W; x++)
			set_pixel(x, y, BLUE);
	for (int y = 45; y < 60; y++)
		for (int x = 0; x < FB_W; x++)
			set_pixel(x, y, WHITE);

	/* 2. Middle Section (y: 60..99): Side-by-side Packing Test Bar
	 * Left (x: 0..539) forced 4-bpp store, Right (x: 540..1079) forced 3-bpp store */
	for (int y = 60; y < 100; y++) {
		/* Left half: 4-bpp Cyan */
		for (int x = 0; x < 540; x++) {
			volatile uint32_t *p4 = (volatile uint32_t *)(con_fb_base + (uintptr_t)y * FB_STRIDE_4BPP + (uintptr_t)x * 4);
			*p4 = CYAN;
		}
		/* Right half: 3-bpp Magenta */
		for (int x = 540; x < FB_W; x++) {
			volatile uint8_t *p3 = con_fb_base + (uintptr_t)y * FB_STRIDE_3BPP + (uintptr_t)x * 3;
			p3[0] = 0xff; /* Blue */
			p3[1] = 0x00; /* Green */
			p3[2] = 0xff; /* Red */
		}
	}

	/* 3. Grid Alignment Section (y: 100..150): Vertical lines check stride correctness */
	for (int y = 100; y < 150; y++) {
		for (int x = 0; x < FB_W; x++) {
			int is_grid = ((x % 40) == 0) || ((y % 25) == 0);
			set_pixel(x, y, is_grid ? WHITE : BLACK);
		}
	}
	con_flush_fb();
}

static void put_char(int col, char ch, uint32_t fg)
{
	if (ch < 0x20 || ch > 0x7e)
		ch = '?';
	const unsigned char *g = font8x16[ch - 0x20];
	int x0 = MARGIN + col * CH_W;
	int y0 = TEXT_START_Y + row * CH_H;

	if (x0 + CH_W > FB_W || y0 + CH_H > FB_H)
		return;

	for (int gy = 0; gy < 16; gy++) {
		for (int gx = 0; gx < 8; gx++) {
			uint32_t c = (g[gy] & (0x80 >> gx)) ? fg : con_bg;
			for (int sy = 0; sy < SCALE; sy++) {
				for (int sx = 0; sx < SCALE; sx++) {
					set_pixel(x0 + gx * SCALE + sx, y0 + gy * SCALE + sy, c);
				}
			}
		}
	}
}

static int put_str(int col, const char *s, uint32_t fg)
{
	while (*s)
		put_char(col++, *s++, fg);
	return col;
}

static void fmt_hex(char *buf, uint64_t v, int digits)
{
	static const char hex[] = "0123456789ABCDEF";
	for (int i = 0; i < digits; i++)
		buf[i] = hex[(v >> (4 * (digits - 1 - i))) & 0xf];
	buf[digits] = 0;
}

static void flush_row(int r)
{
	uintptr_t y_start = TEXT_START_Y + r * CH_H;
	uintptr_t y_end = y_start + CH_H;
	uintptr_t stride = (con_bpp == 4) ? FB_STRIDE_4BPP : FB_STRIDE_3BPP;
	clean_and_invalidate_range((uintptr_t)con_fb_base + y_start * stride,
				   (uintptr_t)con_fb_base + y_end * stride);
}

static int str_len(const char *s)
{
	int len = 0;
	while (s[len])
		len++;
	return len;
}

void con_skip(void)
{
	con_check_page();
	pstore_write("\n");
	row++;
}

void con_str(const char *label, const char *s)
{
	con_check_page();
	pstore_write(label);
	pstore_write(": ");
	pstore_write(s);
	pstore_write("\n");

	int col = put_str(0, label, YELLOW);
	col = col < LABEL_COLS ? LABEL_COLS : col + 1;
	while (*s) {
		if (col >= MAX_COLS) {
			flush_row(row);
			row++;
			con_check_page();
			col = LABEL_COLS;
		}
		put_char(col++, *s++, WHITE);
	}
	flush_row(row);
	row++;
}

void con_hex64(const char *label, uint64_t v)
{
	char buf[19];
	buf[0] = '0';
	buf[1] = 'x';
	fmt_hex(buf + 2, v, 16);
	con_str(label, buf);
}

void con_hex32(const char *label, uint32_t v)
{
	char buf[11];
	buf[0] = '0';
	buf[1] = 'x';
	fmt_hex(buf + 2, v, 8);
	con_str(label, buf);
}

void con_hex(const char *label, uint64_t v)
{
	con_hex64(label, v);
}

void con_hex2(const char *label, const char *a, uint64_t va, const char *b, uint64_t vb)
{
	con_check_page();
	char buf_a[19], buf_b[19];
	buf_a[0] = '0'; buf_a[1] = 'x';
	if (va > 0xffffffffULL)
		fmt_hex(buf_a + 2, va, 16);
	else
		fmt_hex(buf_a + 2, va, 8);

	pstore_write(label);
	pstore_write(": ");
	pstore_write(a);
	pstore_write("=");
	pstore_write(buf_a);

	int col = put_str(0, label, YELLOW);
	col = col < LABEL_COLS ? LABEL_COLS : col + 1;
	col = put_str(col, a, YELLOW);
	col = put_str(col, "=", YELLOW);
	col = put_str(col, buf_a, WHITE);

	if (b) {
		buf_b[0] = '0'; buf_b[1] = 'x';
		if (vb > 0xffffffffULL)
			fmt_hex(buf_b + 2, vb, 16);
		else
			fmt_hex(buf_b + 2, vb, 8);

		pstore_write(" ");
		pstore_write(b);
		pstore_write("=");
		pstore_write(buf_b);

		int need = 1 + str_len(b) + 1 + str_len(buf_b);
		if (col + need > MAX_COLS) {
			flush_row(row);
			row++;
			con_check_page();
			col = LABEL_COLS;
		} else {
			col = put_str(col, " ", WHITE);
		}
		col = put_str(col, b, YELLOW);
		col = put_str(col, "=", YELLOW);
		put_str(col, buf_b, WHITE);
	}
	flush_row(row);
	pstore_write("\n");
	row++;
}

void con_hexdump_64(const char *label, uintptr_t addr)
{
	con_str(label, "");
	for (int line = 0; line < 4; line++) {
		con_check_page();
		char lbuf[11];
		lbuf[0] = '+';
		fmt_hex(lbuf + 1, line * 16, 2);
		lbuf[3] = ':';
		lbuf[4] = 0;
		int col = put_str(1, lbuf, GRAY);

		pstore_write("  ");
		pstore_write(lbuf);
		pstore_write(" ");

		for (int w = 0; w < 4; w++) {
			uint32_t val = *(volatile uint32_t *)(addr + line * 16 + w * 4);
			char wbuf[9];
			fmt_hex(wbuf, val, 8);
			col = put_str(col + 1, wbuf, CYAN);

			pstore_write(wbuf);
			pstore_write(" ");
		}
		pstore_write("\n");
		flush_row(row);
		row++;
	}
}
