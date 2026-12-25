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
	struct swc_constant vc[64], fc[64];
	unsigned nvc = 0, nfc = 0;
	memset(vc, 0, sizeof(vc));
	memset(fc, 0, sizeof(fc));
	for (int i = 5; i < argc; i++) {        /* function constants: v:INDEX=BITS, f:INDEX=BITS, b: both */
		char *eq = strchr(argv[i], '=');
		if (argv[i][0] == '\0' || argv[i][1] != ':' || !eq || nvc == 64 || nfc == 64) {
			printf("bad constant %s\n", argv[i]);
			return 2;
		}
		struct swc_constant c = { (uint32_t)strtoul(argv[i] + 2, NULL, 0), strtoull(eq + 1, NULL, 0), { 0 } };
		if (argv[i][0] != 'f') {
			vc[nvc++] = c;
		}
		if (argv[i][0] != 'v') {
			fc[nfc++] = c;
		}
	}
	static struct swc_constant_decl dl[128];
	for (int k = 0; k < 2; k++) {
		int nd = swc_function_constants(k ? fl : vl, k ? fn : vn, argv[k ? 4 : 2], dl, 128);
		printf("%s declares %d constants", argv[k ? 4 : 2], nd);
		for (int i = 0; i < nd && i < 4; i++) {
			printf("; %u %s %s%s", dl[i].index, dl[i].type, dl[i].name, dl[i].required ? " (required)" : "");
		}
		printf("\n");
	}
	struct swc_shader *vs = vl ? swc_shader_new(vl, vn, argv[2], vc, nvc, 512, err, sizeof(err)) : NULL;
	if (!vs) {
		printf("vs: %s\n", err);
		return 1;
	}
	struct swc_shader *fs = fl ? swc_shader_new(fl, fn, argv[4], fc, nfc, 512, err, sizeof(err)) : NULL;
	if (!fs) {
		printf("fs: %s\n", err);
		return 1;
	}
	swc_shader_info(vs, t, sizeof(t));
	printf("vs %s\n", t);
	swc_shader_info(fs, t, sizeof(t));
	printf("fs %s\n", t);
	struct swc_vattr a[3];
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
	a[2] = a[0];                            /* texcoord0: float2, over the colour's place */
	a[2].attr = 1;
	swc_vertex_format(29, &a[2]);
	a[2].gpu += 16;
	a[2].size -= 16;
	static struct swc_bindings vb, fb;
	const struct swc_sampler_desc sd = { .min_filter = 1, .mag_filter = 1, .anisotropy = 1 };
	vb.buf[0] = (struct swc_buf) { 0x100000000ull, 128 };
	vb.buf[2] = (struct swc_buf) { 0x200000000ull, 64 };
	vb.buf[3] = (struct swc_buf) { 0x200000040ull, 32 };
	fb = vb;
	for (int i = 0; i < SWC_TEXS; i++) {
		fb.tex[i] = (struct swc_texture) { 0x400000000ull + 0x100000u * (unsigned)i, 256, 128, 1024, 80 };
		swc_sampler_state(&sd, &fb.samp[i]);
	}
	static uint32_t out[8192];
	const struct swc_draw dr = { 5, 3, 1 };
	uint32_t n = swc_emit_draw(vs, fs, 0x300000000ull, 0x300001000ull, a, 3, &dr, &vb, &fb, 0x500000000ull, out, 8192, err, sizeof(err));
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
		for (uint32_t k = 1; k <= cnt && k <= 64; k++) {
			printf(" %08x", out[i + k]);
		}
		printf("%s\n", cnt > 64 ? " ..." : "");
		i += 1 + cnt;
	}
	return 0;
}
