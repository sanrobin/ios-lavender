/* Turning 8-bit pictures of one or two channels, for the camera (camfix.c). */
#include <stdint.h>
#include <stddef.h>
#include <string.h>

typedef uint8_t bytes16 __attribute__((vector_size(16)));
typedef uint16_t pairs8 __attribute__((vector_size(16)));

/* n lines v[0], v[step], ... become columns: log2(n) rounds of putting the first and the second half together */
#define ACROSS(type, n, mix_low, mix_high) do { \
	for (int round = 1; round < (n); round *= 2) { \
		type o[n]; \
		for (int i = 0; i < (n) / 2; i++) { \
			o[2 * i] = mix_low(v[i], v[i + (n) / 2]); \
			o[2 * i + 1] = mix_high(v[i], v[i + (n) / 2]); \
		} \
		memcpy(v, o, sizeof(o)); \
	} \
} while (0)
#define LOW16(a, b) __builtin_shufflevector(a, b, 0, 16, 1, 17, 2, 18, 3, 19, 4, 20, 5, 21, 6, 22, 7, 23)
#define HIGH16(a, b) __builtin_shufflevector(a, b, 8, 24, 9, 25, 10, 26, 11, 27, 12, 28, 13, 29, 14, 30, 15, 31)
#define LOW8(a, b) __builtin_shufflevector(a, b, 0, 8, 1, 9, 2, 10, 3, 11)
#define HIGH8(a, b) __builtin_shufflevector(a, b, 4, 12, 5, 13, 6, 14, 7, 15)

/* one by one: what is left at the edges */
static void
turn_points(uint8_t *t, size_t tstride, uint32_t x0, uint32_t x1, uint32_t y0, uint32_t y1, const uint8_t *s, ptrdiff_t dx, ptrdiff_t dy,
    uint32_t channels)
{
	for (uint32_t y = y0; y < y1; y++) {
		const uint8_t *p = s + (ptrdiff_t)y * dy + (ptrdiff_t)x0 * dx;
		for (uint32_t x = x0; x < x1; x++, p += dx) {
			memcpy(t + y * tstride + x * channels, p, channels);
		}
	}
}

/* w x h points to t: the next point of a line is dx bytes on in s, the next line dy; one of the two is a point's size (or minus that) */
static void
turn(uint8_t *t, size_t tstride, uint32_t w, uint32_t h, const uint8_t *s, ptrdiff_t dx, ptrdiff_t dy, uint32_t channels)
{
	const ptrdiff_t px = channels;
	const uint32_t n = 16 / channels;               /* squares of n x n points, a register each line */
	const bool across = dy == px || dy == -px;      /* the source's lines become columns */
	const uint32_t w1 = w / n * n, h1 = across ? h / n * n : h;

	for (uint32_t X = 0; X < w1; X += n) {
		if (!across) {
			break;
		}
		/* n lines of the source at a time, along them */
		for (uint32_t Y = 0; Y < h1; Y += n) {
			const uint8_t *p = s + (ptrdiff_t)X * dx + (ptrdiff_t)Y * dy - (dy < 0 ? 16 - px : 0);
			uint8_t *o = t + Y * tstride + X * channels;
			if (channels == 1) {
				bytes16 v[16];
				for (int i = 0; i < 16; i++) {
					memcpy(&v[i], p + i * dx, 16);
				}
				ACROSS(bytes16, 16, LOW16, HIGH16);
				for (int i = 0; i < 16; i++) {
					memcpy(o + (size_t)i * tstride, &v[dy < 0 ? 15 - i : i], 16);
				}
			} else {
				pairs8 v[8];
				for (int i = 0; i < 8; i++) {
					memcpy(&v[i], p + i * dx, 16);
				}
				ACROSS(pairs8, 8, LOW8, HIGH8);
				for (int i = 0; i < 8; i++) {
					memcpy(o + (size_t)i * tstride, &v[dy < 0 ? 7 - i : i], 16);
				}
			}
		}
	}
	if (!across) {                                  /* lines stay lines: forward, or from the end */
		for (uint32_t y = 0; y < h; y++) {
			const uint8_t *p = s + (ptrdiff_t)y * dy;
			uint8_t *o = t + y * tstride;
			if (dx > 0) {
				memcpy(o, p, (size_t)w * channels);
				continue;
			}
			for (uint32_t x = 0; x < w1; x += n) {
				const uint8_t *q = p + (ptrdiff_t)x * dx - (16 - px);
				if (channels == 1) {
					bytes16 v;
					memcpy(&v, q, 16);
					v = __builtin_shufflevector(v, v, 15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0);
					memcpy(o + x, &v, 16);
				} else {
					pairs8 v;
					memcpy(&v, q, 16);
					v = __builtin_shufflevector(v, v, 7, 6, 5, 4, 3, 2, 1, 0);
					memcpy(o + 2 * x, &v, 16);
				}
			}
		}
	}
	if (across || dx < 0) {
		turn_points(t, tstride, w1, w, 0, h1, s, dx, dy, channels);
		turn_points(t, tstride, 0, w, h1, h, s, dx, dy, channels);
	}
}
