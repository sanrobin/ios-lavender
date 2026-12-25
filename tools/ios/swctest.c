/*
 * swctest (on the PC, against the host Mesa build): compile a vertex and a
 * fragment function with swcomp and print the draw state swc_emit_draw makes,
 * one PM4 packet a line, so the port can be read before the phone runs it.
 *   swctest LIB.metallib VSNAME FS.bc|LIB FSNAME
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "swcomp.h"

static void *
slurp(const char *p, size_t *n)
{
	FILE *f = fopen(p, "rb");
	if (!f) {
		return NULL;
	}
	fseek(f, 0, SEEK_END);
	*n = (size_t)ftell(f);
	fseek(f, 0, SEEK_SET);
	void *b = malloc(*n);
	if (fread(b, 1, *n, f) != *n) {
		b = NULL;
	}
	fclose(f);
	return b;
}

int
main(int argc, char **argv)
{
	if (argc < 5) {
		fprintf(stderr, "usage: swctest VSLIB VSNAME FSLIB FSNAME\n");
		return 2;
	}
	size_t vn, fn;
	void *vl = slurp(argv[1], &vn), *fl = slurp(argv[3], &fn);
	char err[200], t[200];
	struct swc_shader *vs = vl ? swc_shader_new(vl, vn, argv[2], NULL, 0, 512, err, sizeof(err)) : NULL;
	if (!vs) {
		printf("vs: %s\n", err);
		return 1;
	}
	struct swc_shader *fs = fl ? swc_shader_new(fl, fn, argv[4], NULL, 0, 512, err, sizeof(err)) : NULL;
	if (!fs) {
		printf("fs: %s\n", err);
		return 1;
	}
	swc_shader_info(vs, t, sizeof(t));
	printf("vs %s\n", t);
	swc_shader_info(fs, t, sizeof(t));
	printf("fs %s\n", t);
	struct swc_vattr a[2];
	memset(a, 0, sizeof(a));
	a[0].attr = 0;
	swc_vertex_format(31, &a[0]);
	a[0].gpu = 0x100000000ull;
	a[0].size = 128;
	a[0].stride = 32;
	a[1] = a[0];
	a[1].attr = 3;
	a[1].gpu += 16;
	a[1].size -= 16;
	struct swc_buf vb[4] = { { 0x100000000ull, 128 }, { 0, 0 }, { 0x200000000ull, 64 }, { 0, 0 } };
	static uint32_t out[8192];
	uint32_t n = swc_emit_draw(vs, fs, 0x300000000ull, 0x300001000ull, a, 2, vb, vb, 4, out, 8192, err, sizeof(err));
	if (!n) {
		printf("emit: %s\n", err);
		return 1;
	}
	printf("%u dwords\n", n);
	for (uint32_t i = 0; i < n;) {
		uint32_t h = out[i], cnt;
		if ((h >> 28) == 4) {
			cnt = h & 0x7f;
			printf("pkt4 %05x x%u:", (h >> 8) & 0x3ffff, cnt);
		} else if ((h >> 28) == 7) {
			cnt = h & 0x3fff;
			printf("pkt7 op %u x%u:", (h >> 16) & 0x7f, cnt);
		} else {
			printf("?? %08x\n", h);
			return 1;
		}
		for (uint32_t k = 1; k <= cnt && k <= 10; k++) {
			printf(" %08x", out[i + k]);
		}
		printf("%s\n", cnt > 10 ? " ..." : "");
		i += 1 + cnt;
	}
	return 0;
}
