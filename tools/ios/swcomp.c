/*
 * swcomp: AIR to Adreno 5xx machine code on the phone (swcomp.h). The order of
 * the passes is Mesa's ir3_cmdline.c with hakios's AIR mode (both MIT).
 */
#include "swcomp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>

#include "compiler/glsl_types.h"
#include "compiler/nir/nir.h"
#include "compiler/air/nir_air.h"
#include "compiler/air/air_module.h"
#include "ir3/ir3_compiler.h"
#include "ir3/ir3_nir.h"
#include "ir3/ir3_shader.h"
#include "common/freedreno_dev_info.h"
#include "util/ralloc.h"

static struct ir3_compiler *compilers[2];
static unsigned compiler_gpu[2];

static struct ir3_compiler *
compiler_for(unsigned gpu_id)
{
	for (int i = 0; i < 2; i++) {
		if (compilers[i] && compiler_gpu[i] == gpu_id) {
			return compilers[i];
		}
	}
	struct fd_dev_id id = { .gpu_id = gpu_id };
	const struct fd_dev_info *info = fd_dev_info_raw(&id);
	if (!info) {
		return NULL;
	}
	if (!compilers[0]) {
		glsl_type_singleton_init_or_ref();      /* kept for the process's life */
	}
	int slot = compilers[0] ? 1 : 0;
	compilers[slot] = ir3_compiler_create(NULL, &id, info, &(struct ir3_compiler_options) {});
	compiler_gpu[slot] = gpu_id;
	return compilers[slot];
}

static uint64_t
now_us(void)
{
	struct timeval tv;
	gettimeofday(&tv, NULL);
	return (uint64_t)tv.tv_sec * 1000000u + (uint64_t)tv.tv_usec;
}

static int
is_metallib(const void *lib, size_t size)
{
	return size >= 4 && memcmp(lib, "MTLB", 4) == 0;
}

/* a bare AIR module (LLVM bitcode, raw or in its 0x0B17C0DE wrapper) is a library of one function */
static int
is_bitcode(const void *lib, size_t size)
{
	const unsigned char *b = lib;
	return size >= 4 && ((b[0] == 'B' && b[1] == 'C' && b[2] == 0xc0 && b[3] == 0xde) ||
	    (b[0] == 0xde && b[1] == 0xc0 && b[2] == 0x17 && b[3] == 0x0b));
}

int
swc_library_functions(const void *lib, size_t size)
{
	if (is_bitcode(lib, size)) {
		return 1;
	}
	struct air_metallib m;
	const char *err;
	void *mem = ralloc_context(NULL);
	int n = is_metallib(lib, size) && air_metallib_parse(mem, lib, size, &m, &err) ? (int)m.num_functions : -1;
	ralloc_free(mem);
	return n;
}

int
swc_library_function_type(const void *lib, size_t size, const char *name)
{
	if (is_bitcode(lib, size)) {
		return 3;       /* unqualified: the module's metadata decides when it compiles */
	}
	struct air_metallib m;
	const char *err;
	void *mem = ralloc_context(NULL);
	int t = -1;
	if (is_metallib(lib, size) && air_metallib_parse(mem, lib, size, &m, &err)) {
		for (unsigned i = 0; i < m.num_functions; i++) {
			if (strcmp(m.functions[i].name, name) == 0) {
				t = m.functions[i].type;
			}
		}
	}
	ralloc_free(mem);
	return t;
}

const char *
swc_library_function_name(const void *lib, size_t size, int i)
{
	static char name[128];
	struct air_metallib m;
	const char *err;
	void *mem = ralloc_context(NULL);
	const char *r = NULL;
	if (is_metallib(lib, size) && air_metallib_parse(mem, lib, size, &m, &err) && i >= 0 && (unsigned)i < m.num_functions) {
		snprintf(name, sizeof(name), "%s", m.functions[i].name);
		r = name;
	}
	ralloc_free(mem);
	return r;
}

int
swc_compile(const void *lib, size_t size, const char *entry, const struct swc_constant *fc, unsigned nfc,
    unsigned gpu_id, struct swc_result *r)
{
	memset(r, 0, sizeof(*r));
	uint64_t t0 = now_us();
	struct ir3_compiler *compiler = compiler_for(gpu_id);
	if (!compiler) {
		snprintf(r->err, sizeof(r->err), "no ir3 compiler for gpu %u", gpu_id);
		return -1;
	}
	void *mem = ralloc_context(NULL);
	const void *bitcode = lib;
	size_t bitcode_size = size;
	const char *err = NULL;
	if (is_metallib(lib, size)) {
		struct air_metallib m;
		if (!air_metallib_parse(mem, lib, size, &m, &err)) {
			snprintf(r->err, sizeof(r->err), "metallib: %s", err ? err : "?");
			ralloc_free(mem);
			return -1;
		}
		unsigned pick = m.num_functions;
		for (unsigned i = 0; i < m.num_functions; i++) {
			if (entry && strcmp(entry, m.functions[i].name) == 0) {
				pick = i;
			}
		}
		if (pick == m.num_functions) {
			snprintf(r->err, sizeof(r->err), "no function %s", entry ? entry : "(null)");
			ralloc_free(mem);
			return -1;
		}
		bitcode = m.functions[pick].bitcode;
		bitcode_size = m.functions[pick].bitcode_size;
	}
	struct air_constant_value *cv = NULL;
	unsigned ncv = air_module_function_constants(mem, bitcode, bitcode_size, &cv);
	for (unsigned j = 0; j < nfc; j++) {
		for (unsigned i = 0; i < ncv; i++) {
			if (cv[i].index == fc[j].index) {
				cv[i].bits = fc[j].bits;
				memcpy(cv[i].more, fc[j].more, sizeof(cv[i].more));
				cv[i].supplied = true;
			}
		}
	}
	const struct air_to_nir_options options = { .constants = cv, .num_constants = ncv };
	struct air_shader_info info;
	nir_shader *nir = air_to_nir(mem, bitcode, bitcode_size, NULL, &options, ir3_get_compiler_options(compiler), &info, &err);
	if (!nir) {
		snprintf(r->err, sizeof(r->err), "front end: %s", err ? err : "?");
		ralloc_free(mem);
		return -1;
	}
	r->num_resources = info.num_resources;
	r->num_varyings = info.num_varyings;
	r->num_render_targets = info.num_render_targets;
	gl_shader_stage stage = nir->info.stage;
	r->stage = stage == MESA_SHADER_VERTEX ? 0 : stage == MESA_SHADER_FRAGMENT ? 1 : stage == MESA_SHADER_COMPUTE ? 2 : -1;
	NIR_PASS(_, nir, nir_lower_system_values);
	NIR_PASS(_, nir, nir_lower_compute_system_values, NULL);
	NIR_PASS(_, nir, nir_lower_io, nir_var_shader_in | nir_var_shader_out, ir3_glsl_type_size,
	    nir_lower_io_use_interpolated_input_intrinsics);
	const struct ir3_shader_nir_options nopts = { 0 };
	ir3_nir_lower_io_to_temporaries(nir);
	ir3_finalize_nir(compiler, &nopts, nir);
	struct ir3_shader *shader = rzalloc_size(mem, sizeof(*shader));
	shader->compiler = compiler;
	shader->type = stage;
	shader->nir = nir;
	ir3_nir_post_finalize(shader);
	struct ir3_shader_variant *v = rzalloc_size(shader, sizeof(*v));
	v->type = shader->type;
	v->compiler = compiler;
	v->const_state = rzalloc_size(v, sizeof(*v->const_state));
	shader->variants = v;
	shader->variant_count = 1;
	if (ir3_compile_shader_nir(compiler, shader, v)) {
		snprintf(r->err, sizeof(r->err), "ir3 refused it");
		ralloc_free(mem);
		return -1;
	}
	uint32_t *bin = ir3_shader_assemble(v);
	if (!bin) {
		snprintf(r->err, sizeof(r->err), "ir3 assemble failed");
		ralloc_free(mem);
		return -1;
	}
	r->ndwords = v->info.size / 4;
	r->words = malloc(v->info.size);
	if (r->words) {
		memcpy(r->words, bin, v->info.size);
	}
	r->instrlen = v->instrlen;
	r->instrs = v->info.instrs_count;
	r->nops = v->info.nops_count;
	r->max_reg = v->info.max_reg;
	r->max_half_reg = v->info.max_half_reg;
	r->constlen = v->constlen;
	r->usec = now_us() - t0;
	ralloc_free(mem);
	return r->words ? 0 : -1;
}

void
swc_free(struct swc_result *r)
{
	free(r->words);
	r->words = NULL;
}

/* ======================================================================== */
/* Shaders kept for drawing, and their draw state (a port of Mesa's a5xx     */
/* driver: fd5_program.c fd5_program_emit, fd5_emit.c fd5_emit_vertex_bufs,  */
/* ir3_const.h ir3_emit_user_consts / ir3_emit_ubos / ir3_emit_immediates;   */
/* MIT). No binning pass, no stream out, no tessellation or geometry.        */
/* ======================================================================== */
#include "adreno_common.xml.h"
#include "adreno_pm4.xml.h"
#include "a3xx.xml.h"
#include "a5xx.xml.h"

struct swc_shader {
	void *mem;
	struct ir3_shader *shader;
	struct ir3_shader_variant *v;
	uint32_t *code;
	uint32_t ndwords;
	int stage;
};

/* a function's module: the library's own bytes, for a bare module */
static int
find_module(void *mem, const void *lib, size_t size, const char *entry, const void **bitcode, size_t *bitcode_size,
    char *err, size_t errlen)
{
	struct air_metallib m;
	const char *e = NULL;
	if (!is_metallib(lib, size)) {
		*bitcode = lib;
		*bitcode_size = size;
		return 1;
	}
	if (!air_metallib_parse(mem, lib, size, &m, &e)) {
		snprintf(err, errlen, "metallib: %s", e ? e : "?");
		return 0;
	}
	for (unsigned i = 0; i < m.num_functions; i++) {
		if (entry && strcmp(entry, m.functions[i].name) == 0) {
			*bitcode = m.functions[i].bitcode;
			*bitcode_size = m.functions[i].bitcode_size;
			return 1;
		}
	}
	snprintf(err, errlen, "no function %s", entry ? entry : "(null)");
	return 0;
}

/* !air.function_constants: { the global, "type", "name", i32 index, i1 required } */
int
swc_function_constants(const void *lib, size_t size, const char *entry, struct swc_constant_decl *d, int max)
{
	char err[8];
	const char *e = NULL;
	const void *bitcode;
	size_t bitcode_size;
	int n = 0;
	void *mem = ralloc_context(NULL);
	struct air_module *m = find_module(mem, lib, size, entry, &bitcode, &bitcode_size, err, sizeof(err)) ?
	    air_module_read(mem, bitcode, bitcode_size, &e) : NULL;
	for (unsigned i = 0; m && i < m->num_named_md; i++) {
		if (strcmp(m->named_md[i].name, "air.function_constants") != 0) {
			continue;
		}
		for (unsigned k = 0; k < m->named_md[i].num_ops; k++) {
			const struct air_md *node = m->named_md[i].ops[k];
			uint64_t index, required = 0;
			if (!node || node->kind != AIR_MD_NODE || node->num_ops < 4 || !node->ops[1] || !node->ops[2] || !node->ops[3] ||
			    node->ops[1]->kind != AIR_MD_STRING || node->ops[2]->kind != AIR_MD_STRING ||
			    node->ops[3]->kind != AIR_MD_VALUE || !air_const_uint(node->ops[3]->value, &index)) {
				continue;
			}
			if (node->num_ops > 4 && node->ops[4] && node->ops[4]->kind == AIR_MD_VALUE) {
				air_const_uint(node->ops[4]->value, &required);
			}
			if (n < max) {
				snprintf(d[n].type, sizeof(d[n].type), "%.*s", (int)node->ops[1]->len, node->ops[1]->str);
				snprintf(d[n].name, sizeof(d[n].name), "%.*s", (int)node->ops[2]->len, node->ops[2]->str);
				d[n].index = (uint32_t)index;
				d[n].required = required != 0;
			}
			n++;
		}
	}
	ralloc_free(mem);
	return n;
}

/*
 * What swc_emit_draw does not bind yet: anything but constant buffers. Asked of the optimised shader, not of the
 * module's argument list: QuartzCore's uber shaders declare every texture and buffer, and the function constants
 * decide which are used.
 */
static int
unserved(nir_shader *nir, char *err, size_t errlen)
{
	nir_foreach_function_impl(impl, nir) {
		nir_foreach_block(block, impl) {
			nir_foreach_instr(instr, block) {
				if (instr->type == nir_instr_type_tex) {
					nir_tex_instr *t = nir_instr_as_tex(instr);
					snprintf(err, errlen, "samples texture %u: not served", t->texture_index);
					return 1;
				}
				if (instr->type != nir_instr_type_intrinsic) {
					continue;
				}
				const char *n = nir_intrinsic_infos[nir_instr_as_intrinsic(instr)->intrinsic].name;
				if (strstr(n, "ssbo") || strstr(n, "image") || strstr(n, "global") || strstr(n, "shared")) {
					snprintf(err, errlen, "uses %s: not served", n);
					return 1;
				}
			}
		}
	}
	return 0;
}

struct swc_shader *
swc_shader_new(const void *lib, size_t size, const char *entry, const struct swc_constant *fc, unsigned nfc,
    unsigned gpu_id, char *err, size_t errlen)
{
	struct ir3_compiler *compiler = compiler_for(gpu_id);
	if (!compiler) {
		snprintf(err, errlen, "no ir3 compiler for gpu %u", gpu_id);
		return NULL;
	}
	void *mem = ralloc_context(NULL);
	const void *bitcode;
	size_t bitcode_size;
	const char *e = NULL;
	if (!find_module(mem, lib, size, entry, &bitcode, &bitcode_size, err, errlen)) {
		ralloc_free(mem);
		return NULL;
	}
	struct air_constant_value *cv = NULL;
	unsigned ncv = air_module_function_constants(mem, bitcode, bitcode_size, &cv);
	for (unsigned j = 0; j < nfc; j++) {
		for (unsigned i = 0; i < ncv; i++) {
			if (cv[i].index == fc[j].index) {
				cv[i].bits = fc[j].bits;
				memcpy(cv[i].more, fc[j].more, sizeof(cv[i].more));
				cv[i].supplied = true;
			}
		}
	}
	const struct air_to_nir_options options = { .constants = cv, .num_constants = ncv };
	struct air_shader_info info;
	nir_shader *nir = air_to_nir(mem, bitcode, bitcode_size, NULL, &options, ir3_get_compiler_options(compiler), &info, &e);
	if (!nir) {
		snprintf(err, errlen, "front end: %s", e ? e : "?");
		ralloc_free(mem);
		return NULL;
	}
	/* QuartzCore's shaders build a config struct in memory at fixed offsets: registers, not private memory */
	NIR_PASS(_, nir, nir_lower_scratch_to_var);
	NIR_PASS(_, nir, nir_lower_indirect_derefs, nir_var_function_temp, ~0u);
	NIR_PASS(_, nir, nir_lower_vars_to_ssa);
	gl_shader_stage stage = nir->info.stage;
	NIR_PASS(_, nir, nir_lower_system_values);
	NIR_PASS(_, nir, nir_lower_compute_system_values, NULL);
	NIR_PASS(_, nir, nir_lower_io, nir_var_shader_in | nir_var_shader_out, ir3_glsl_type_size,
	    nir_lower_io_use_interpolated_input_intrinsics);
	const struct ir3_shader_nir_options nopts = { 0 };
	ir3_nir_lower_io_to_temporaries(nir);
	ir3_finalize_nir(compiler, &nopts, nir);
	if (unserved(nir, err, errlen)) {
		ralloc_free(mem);
		return NULL;
	}
	struct ir3_shader *shader = rzalloc_size(mem, sizeof(*shader));
	shader->compiler = compiler;
	shader->type = stage;
	shader->nir = nir;
	ir3_nir_post_finalize(shader);
	struct ir3_shader_variant *v = rzalloc_size(shader, sizeof(*v));
	v->type = shader->type;
	v->compiler = compiler;
	v->const_state = rzalloc_size(v, sizeof(*v->const_state));
	shader->variants = v;
	shader->variant_count = 1;
	if (ir3_compile_shader_nir(compiler, shader, v)) {
		snprintf(err, errlen, "ir3 refused it");
		ralloc_free(mem);
		return NULL;
	}
	if (v->pvtmem_size > 0) {
		snprintf(err, errlen, "needs private memory (%u bytes): not served", v->pvtmem_size);
		ralloc_free(mem);
		return NULL;
	}
	uint32_t *bin = ir3_shader_assemble(v);
	struct swc_shader *s = bin ? rzalloc_size(mem, sizeof(*s)) : NULL;
	if (!s) {
		snprintf(err, errlen, "ir3 assemble failed");
		ralloc_free(mem);
		return NULL;
	}
	if (getenv("SWC_DISASM")) {
		ir3_shader_disasm(v, bin, stdout);
	}
	s->mem = mem;
	s->shader = shader;
	s->v = v;
	s->code = bin;
	s->ndwords = v->info.size / 4;
	s->stage = stage == MESA_SHADER_VERTEX ? 0 : stage == MESA_SHADER_FRAGMENT ? 1 : stage == MESA_SHADER_COMPUTE ? 2 : -1;
	return s;
}

void
swc_shader_free(struct swc_shader *s)
{
	if (s) {
		ralloc_free(s->mem);
	}
}

int
swc_shader_stage(const struct swc_shader *s)
{
	return s->stage;
}

const uint32_t *
swc_shader_code(const struct swc_shader *s, uint32_t *ndwords)
{
	*ndwords = s->ndwords;
	return s->code;
}

uint32_t
swc_shader_info(const struct swc_shader *s, char *t, size_t n)
{
	const struct ir3_shader_variant *v = s->v;
	return (uint32_t)snprintf(t, n, "stage %d, %u instrs, instrlen %u, regs %d/%d, constlen %u, in %u out %u",
	    s->stage, v->info.instrs_count, v->instrlen, v->info.max_reg + 1, v->info.max_half_reg + 1, v->constlen,
	    v->inputs_count, v->outputs_count);
}

int
swc_vertex_format(uint32_t mtl, struct swc_vattr *a)
{
	/* MTLVertexFormat: UChar4Normalized 9, Float 28, Float2 29, Float3 30, Float4 31, Half2 25, Half4 27,
	 * UChar4Normalized_BGRA 42 */
	a->swap = WZYX;
	a->isint = 0;
	switch (mtl) {
	case 9: a->vfmt = VFMT5_8_8_8_8_UNORM; return 1;
	case 42: a->vfmt = VFMT5_8_8_8_8_UNORM; a->swap = WXYZ; return 1;
	case 25: a->vfmt = VFMT5_16_16_FLOAT; return 1;
	case 27: a->vfmt = VFMT5_16_16_16_16_FLOAT; return 1;
	case 28: a->vfmt = VFMT5_32_FLOAT; return 1;
	case 29: a->vfmt = VFMT5_32_32_FLOAT; return 1;
	case 30: a->vfmt = VFMT5_32_32_32_FLOAT; return 1;
	case 31: a->vfmt = VFMT5_32_32_32_32_FLOAT; return 1;
	}
	return 0;
}

/* a tiny ring: PKT4/PKT7 with their parity bits, as freedreno_pm4.h */
struct ring {
	uint32_t *p;
	uint32_t n, cap;
	int over;
};

static void
ring_put(struct ring *r, uint32_t v)
{
	if (r->n < r->cap) {
		r->p[r->n] = v;
	} else {
		r->over = 1;
	}
	r->n++;
}

static uint32_t
odd_parity(uint32_t v)
{
	return (0x9669 >> (0xf & (v ^ (v >> 4) ^ (v >> 8) ^ (v >> 12) ^ (v >> 16) ^ (v >> 20) ^ (v >> 24) ^ (v >> 28)))) & 1;
}

static void
OUT_PKT4(struct ring *r, uint32_t reg, uint32_t cnt)
{
	ring_put(r, 0x40000000u | cnt | (odd_parity(cnt) << 7) | ((reg & 0x3ffff) << 8) | (odd_parity(reg) << 27));
}

static void
OUT_PKT7(struct ring *r, uint32_t op, uint32_t cnt)
{
	ring_put(r, 0x70000000u | (cnt & 0x3fff) | (odd_parity(cnt) << 15) | ((op & 0x7f) << 16) | (odd_parity(op) << 23));
}

#define OUT_RING ring_put
#define COND(b, v) ((b) ? (v) : 0)
#define CONDREG(r, v) COND(VALIDREG(r), (v))

static void
out_addr(struct ring *r, uint64_t a, uint32_t or_lo)
{
	ring_put(r, (uint32_t)a | or_lo);
	ring_put(r, (uint32_t)(a >> 32));
}

enum { VS = 0, FS = 1 };
struct stage {
	const struct ir3_shader_variant *v;
	const struct ir3_info *i;
	uint8_t constoff, constlen, instroff, instrlen;
	uint64_t code;
};

static uint32_t
sb_of(const struct ir3_shader_variant *v)
{
	return v->type == MESA_SHADER_VERTEX ? SB4_VS_SHADER : SB4_FS_SHADER;
}

static void
setup_stages(struct stage *s)
{
	for (int i = 0; i < 2; i++) {
		s[i].i = &s[i].v->info;
		s[i].constlen = s[i].v->constlen / 4;
		s[i].instrlen = s[i].v->instrlen;
	}
	if (s[VS].instrlen + s[FS].instrlen > 64) {
		if (s[FS].instrlen < 64) {
			s[VS].instrlen = 0;
		} else if (s[VS].instrlen < 64) {
			s[FS].instrlen = 0;
		} else {
			s[VS].instrlen = s[FS].instrlen = 0;
		}
	}
	s[VS].constoff = 0;
	s[FS].constoff = s[VS].constlen;
	s[VS].instroff = 0;
	s[FS].instroff = 64 - s[FS].instrlen;
}

static inline uint32_t
next_regid(uint32_t reg, uint32_t increment)
{
	return VALIDREG(reg) ? reg + increment : regid(63, 0);
}

/* Mesa 25.0.7 fd5_program.c writes the 2-bit modes as numbers: 1 flat (2 zero, 3 one for point sprites) */
static void
set_interp_mode(uint32_t *vinterp, unsigned loc, uint32_t mode)
{
	vinterp[loc / 16] |= mode << ((loc % 16) * 2);
}

static void
emit_shader_obj(struct ring *r, const struct stage *st, uint32_t reg)
{
	OUT_PKT4(r, reg, 6);
	out_addr(r, st->code, 0);                       /* SP_xS_OBJ_START */
	OUT_RING(r, 0);                                 /* SP_xS_PVT_MEM_PARAM: no private memory (refused at compile) */
	OUT_RING(r, 0);
	OUT_RING(r, 0);
	OUT_RING(r, 0);                                 /* SP_xS_PVT_MEM_SIZE */
}

static void
emit_shader(struct ring *r, const struct stage *st)
{
	OUT_PKT7(r, CP_LOAD_STATE4, 3);
	OUT_RING(r, CP_LOAD_STATE4_0_DST_OFF(0) | CP_LOAD_STATE4_0_STATE_SRC(SS4_INDIRECT) |
	    CP_LOAD_STATE4_0_STATE_BLOCK(sb_of(st->v)) | CP_LOAD_STATE4_0_NUM_UNIT(st->v->instrlen));
	out_addr(r, st->code, CP_LOAD_STATE4_1_STATE_TYPE(ST4_SHADER));
}

static void
program_emit(struct ring *ring, struct stage *s)
{
	uint32_t color_regid[8];
	uint32_t face_regid, coord_regid, zwcoord_regid, samp_id_regid, samp_mask_regid;
	uint32_t ij_regid[IJ_COUNT], vertex_regid, instance_regid;
	enum a3xx_threadsize fssz;
	int i, j;

	setup_stages(s);
	uint8_t clip_mask = s[VS].v->clip_mask, cull_mask = s[VS].v->cull_mask;
	uint8_t clip_cull_mask = clip_mask | cull_mask;
	fssz = s[FS].i->double_threadsize ? FOUR_QUADS : TWO_QUADS;
	vertex_regid = ir3_find_sysval_regid(s[VS].v, SYSTEM_VALUE_VERTEX_ID_ZERO_BASE);
	instance_regid = ir3_find_sysval_regid(s[VS].v, SYSTEM_VALUE_INSTANCE_ID);
	if (s[FS].v->color0_mrt) {
		for (i = 0; i < 8; i++) {
			color_regid[i] = ir3_find_output_regid(s[FS].v, FRAG_RESULT_COLOR);
		}
	} else {
		for (i = 0; i < 8; i++) {
			color_regid[i] = ir3_find_output_regid(s[FS].v, FRAG_RESULT_DATA0 + i);
		}
	}
	samp_id_regid = ir3_find_sysval_regid(s[FS].v, SYSTEM_VALUE_SAMPLE_ID);
	samp_mask_regid = ir3_find_sysval_regid(s[FS].v, SYSTEM_VALUE_SAMPLE_MASK_IN);
	face_regid = ir3_find_sysval_regid(s[FS].v, SYSTEM_VALUE_FRONT_FACE);
	coord_regid = ir3_find_sysval_regid(s[FS].v, SYSTEM_VALUE_FRAG_COORD);
	zwcoord_regid = next_regid(coord_regid, 2);
	for (i = 0; i < IJ_COUNT; i++) {
		ij_regid[i] = ir3_find_sysval_regid(s[FS].v, SYSTEM_VALUE_BARYCENTRIC_PERSP_PIXEL + i);
	}

	OUT_PKT4(ring, REG_A5XX_HLSQ_VS_CONFIG, 5);
	OUT_RING(ring, A5XX_HLSQ_VS_CONFIG_CONSTOBJECTOFFSET(s[VS].constoff) | A5XX_HLSQ_VS_CONFIG_SHADEROBJOFFSET(s[VS].instroff) |
	    A5XX_HLSQ_VS_CONFIG_ENABLED);
	OUT_RING(ring, A5XX_HLSQ_FS_CONFIG_CONSTOBJECTOFFSET(s[FS].constoff) | A5XX_HLSQ_FS_CONFIG_SHADEROBJOFFSET(s[FS].instroff) |
	    A5XX_HLSQ_FS_CONFIG_ENABLED);
	OUT_RING(ring, 0);
	OUT_RING(ring, 0);
	OUT_RING(ring, 0);
	OUT_PKT4(ring, REG_A5XX_HLSQ_CS_CONFIG, 1);
	OUT_RING(ring, 0);
	OUT_PKT4(ring, REG_A5XX_HLSQ_VS_CNTL, 5);
	OUT_RING(ring, A5XX_HLSQ_VS_CNTL_INSTRLEN(s[VS].instrlen) | COND(s[VS].v->has_ssbo, A5XX_HLSQ_VS_CNTL_SSBO_ENABLE));
	OUT_RING(ring, A5XX_HLSQ_FS_CNTL_INSTRLEN(s[FS].instrlen) | COND(s[FS].v->has_ssbo, A5XX_HLSQ_FS_CNTL_SSBO_ENABLE));
	OUT_RING(ring, 0);
	OUT_RING(ring, 0);
	OUT_RING(ring, 0);
	OUT_PKT4(ring, REG_A5XX_SP_VS_CONFIG, 5);
	OUT_RING(ring, A5XX_SP_VS_CONFIG_CONSTOBJECTOFFSET(s[VS].constoff) | A5XX_SP_VS_CONFIG_SHADEROBJOFFSET(s[VS].instroff) |
	    A5XX_SP_VS_CONFIG_ENABLED);
	OUT_RING(ring, A5XX_SP_FS_CONFIG_CONSTOBJECTOFFSET(s[FS].constoff) | A5XX_SP_FS_CONFIG_SHADEROBJOFFSET(s[FS].instroff) |
	    A5XX_SP_FS_CONFIG_ENABLED);
	OUT_RING(ring, 0);
	OUT_RING(ring, 0);
	OUT_RING(ring, 0);
	OUT_PKT4(ring, REG_A5XX_SP_CS_CONFIG, 1);
	OUT_RING(ring, 0);
	OUT_PKT4(ring, REG_A5XX_HLSQ_VS_CONSTLEN, 2);
	OUT_RING(ring, s[VS].constlen);
	OUT_RING(ring, s[VS].instrlen);
	OUT_PKT4(ring, REG_A5XX_HLSQ_FS_CONSTLEN, 2);
	OUT_RING(ring, s[FS].constlen);
	OUT_RING(ring, s[FS].instrlen);
	OUT_PKT4(ring, REG_A5XX_HLSQ_HS_CONSTLEN, 2);
	OUT_RING(ring, 0);
	OUT_RING(ring, 0);
	OUT_PKT4(ring, REG_A5XX_HLSQ_DS_CONSTLEN, 2);
	OUT_RING(ring, 0);
	OUT_RING(ring, 0);
	OUT_PKT4(ring, REG_A5XX_HLSQ_GS_CONSTLEN, 2);
	OUT_RING(ring, 0);
	OUT_RING(ring, 0);
	OUT_PKT4(ring, REG_A5XX_HLSQ_CS_CONSTLEN, 2);
	OUT_RING(ring, 0);
	OUT_RING(ring, 0);
	OUT_PKT4(ring, REG_A5XX_SP_VS_CTRL_REG0, 1);
	OUT_RING(ring, A5XX_SP_VS_CTRL_REG0_HALFREGFOOTPRINT(s[VS].i->max_half_reg + 1) |
	    A5XX_SP_VS_CTRL_REG0_FULLREGFOOTPRINT(s[VS].i->max_reg + 1) | COND(s[VS].instrlen != 0, A5XX_SP_VS_CTRL_REG0_BUFFER) |
	    0x2 | A5XX_SP_VS_CTRL_REG0_BRANCHSTACK(ir3_shader_branchstack_hw(s[VS].v)));

	/* link_vs */
	uint32_t pos_regid = ir3_find_output_regid(s[VS].v, VARYING_SLOT_POS);
	uint32_t psize_regid = ir3_find_output_regid(s[VS].v, VARYING_SLOT_PSIZ);
	uint32_t clip0_regid = ir3_find_output_regid(s[VS].v, VARYING_SLOT_CLIP_DIST0);
	uint32_t clip1_regid = ir3_find_output_regid(s[VS].v, VARYING_SLOT_CLIP_DIST1);
	struct ir3_shader_linkage l;
	memset(&l, 0, sizeof(l));
	ir3_link_shaders(&l, s[VS].v, s[FS].v, true);
	uint32_t varmask[4];
	memcpy(varmask, l.varmask, sizeof(varmask));
	uint8_t clip0_loc = l.clip0_loc, clip1_loc = l.clip1_loc, psize_loc = ~0;
	uint8_t pos_loc = l.max_loc;
	if (VALIDREG(pos_regid)) {
		ir3_link_add(&l, VARYING_SLOT_POS, pos_regid, 0xf, l.max_loc);
	}
	if (VALIDREG(psize_regid)) {
		psize_loc = l.max_loc;
		ir3_link_add(&l, VARYING_SLOT_PSIZ, psize_regid, 0x1, l.max_loc);
	}
	if (clip0_loc == 0xff && VALIDREG(clip0_regid) && (clip_cull_mask & 0xf) != 0) {
		clip0_loc = l.max_loc;
		ir3_link_add(&l, VARYING_SLOT_CLIP_DIST0, clip0_regid, clip_cull_mask & 0xf, l.max_loc);
	}
	if (clip1_loc == 0xff && VALIDREG(clip1_regid) && (clip_cull_mask >> 4) != 0) {
		clip1_loc = l.max_loc;
		ir3_link_add(&l, VARYING_SLOT_CLIP_DIST1, clip1_regid, clip_cull_mask >> 4, l.max_loc);
	}

	OUT_PKT4(ring, REG_A5XX_VPC_VAR_DISABLE(0), 4);
	for (i = 0; i < 4; i++) {
		OUT_RING(ring, ~varmask[i]);
	}
	for (i = 0, j = 0; i < 16 && j < l.cnt; i++) {
		uint32_t reg = 0;
		OUT_PKT4(ring, REG_A5XX_SP_VS_OUT_REG(i), 1);
		reg |= A5XX_SP_VS_OUT_REG_A_REGID(l.var[j].regid);
		reg |= A5XX_SP_VS_OUT_REG_A_COMPMASK(l.var[j].compmask);
		j++;
		reg |= A5XX_SP_VS_OUT_REG_B_REGID(l.var[j].regid);
		reg |= A5XX_SP_VS_OUT_REG_B_COMPMASK(l.var[j].compmask);
		j++;
		OUT_RING(ring, reg);
	}
	for (i = 0, j = 0; i < 8 && j < l.cnt; i++) {
		uint32_t reg = 0;
		OUT_PKT4(ring, REG_A5XX_SP_VS_VPC_DST_REG(i), 1);
		reg |= A5XX_SP_VS_VPC_DST_REG_OUTLOC0(l.var[j++].loc);
		reg |= A5XX_SP_VS_VPC_DST_REG_OUTLOC1(l.var[j++].loc);
		reg |= A5XX_SP_VS_VPC_DST_REG_OUTLOC2(l.var[j++].loc);
		reg |= A5XX_SP_VS_VPC_DST_REG_OUTLOC3(l.var[j++].loc);
		OUT_RING(ring, reg);
	}
	emit_shader_obj(ring, &s[VS], REG_A5XX_SP_VS_OBJ_START_LO);
	if (s[VS].instrlen) {
		emit_shader(ring, &s[VS]);
	}
	OUT_PKT4(ring, REG_A5XX_PC_PRIM_VTX_CNTL, 1);
	OUT_RING(ring, COND(s[VS].v->writes_psize, A5XX_PC_PRIM_VTX_CNTL_PSIZE));
	OUT_PKT4(ring, REG_A5XX_SP_PRIMITIVE_CNTL, 1);
	OUT_RING(ring, A5XX_SP_PRIMITIVE_CNTL_VSOUT(l.cnt));
	OUT_PKT4(ring, REG_A5XX_VPC_CNTL_0, 1);
	OUT_RING(ring, A5XX_VPC_CNTL_0_STRIDE_IN_VPC(l.max_loc) | COND(s[FS].v->total_in > 0, A5XX_VPC_CNTL_0_VARYING) | 0x10000);
	emit_shader_obj(ring, &s[FS], REG_A5XX_SP_FS_OBJ_START_LO);
	OUT_PKT4(ring, REG_A5XX_HLSQ_CONTROL_0_REG, 5);
	OUT_RING(ring, A5XX_HLSQ_CONTROL_0_REG_FSTHREADSIZE(fssz) | A5XX_HLSQ_CONTROL_0_REG_CSTHREADSIZE(TWO_QUADS) | 0x00000880);
	OUT_RING(ring, A5XX_HLSQ_CONTROL_1_REG_PRIMALLOCTHRESHOLD(63));
	OUT_RING(ring, A5XX_HLSQ_CONTROL_2_REG_FACEREGID(face_regid) | A5XX_HLSQ_CONTROL_2_REG_SAMPLEID(samp_id_regid) |
	    A5XX_HLSQ_CONTROL_2_REG_SAMPLEMASK(samp_mask_regid) | A5XX_HLSQ_CONTROL_2_REG_CENTERRHW(ij_regid[IJ_PERSP_CENTER_RHW]));
	OUT_RING(ring, A5XX_HLSQ_CONTROL_3_REG_IJ_PERSP_PIXEL(ij_regid[IJ_PERSP_PIXEL]) |
	    A5XX_HLSQ_CONTROL_3_REG_IJ_LINEAR_PIXEL(ij_regid[IJ_LINEAR_PIXEL]) |
	    A5XX_HLSQ_CONTROL_3_REG_IJ_PERSP_CENTROID(ij_regid[IJ_PERSP_CENTROID]) |
	    A5XX_HLSQ_CONTROL_3_REG_IJ_LINEAR_CENTROID(ij_regid[IJ_LINEAR_CENTROID]));
	OUT_RING(ring, A5XX_HLSQ_CONTROL_4_REG_XYCOORDREGID(coord_regid) | A5XX_HLSQ_CONTROL_4_REG_ZWCOORDREGID(zwcoord_regid) |
	    A5XX_HLSQ_CONTROL_4_REG_IJ_PERSP_SAMPLE(ij_regid[IJ_PERSP_SAMPLE]) |
	    A5XX_HLSQ_CONTROL_4_REG_IJ_LINEAR_SAMPLE(ij_regid[IJ_LINEAR_SAMPLE]));
	OUT_PKT4(ring, REG_A5XX_SP_FS_CTRL_REG0, 1);
	OUT_RING(ring, COND(s[FS].v->total_in > 0, A5XX_SP_FS_CTRL_REG0_VARYING) | 0x40002 |
	    COND(s[FS].instrlen != 0, A5XX_SP_FS_CTRL_REG0_BUFFER) | A5XX_SP_FS_CTRL_REG0_THREADSIZE(fssz) |
	    A5XX_SP_FS_CTRL_REG0_HALFREGFOOTPRINT(s[FS].i->max_half_reg + 1) |
	    A5XX_SP_FS_CTRL_REG0_FULLREGFOOTPRINT(s[FS].i->max_reg + 1) |
	    A5XX_SP_FS_CTRL_REG0_BRANCHSTACK(ir3_shader_branchstack_hw(s[FS].v)) |
	    COND(s[FS].v->need_pixlod, A5XX_SP_FS_CTRL_REG0_PIXLODENABLE));
	OUT_PKT4(ring, REG_A5XX_HLSQ_UPDATE_CNTL, 1);
	OUT_RING(ring, 0x020fffff);
	OUT_PKT4(ring, REG_A5XX_VPC_GS_SIV_CNTL, 1);
	OUT_RING(ring, 0x0000ffff);
	OUT_PKT4(ring, REG_A5XX_SP_SP_CNTL, 1);
	OUT_RING(ring, 0x00000010);
	uint32_t lin = CONDREG(ij_regid[IJ_LINEAR_PIXEL], 1) || s[FS].v->fragcoord_compmask != 0 || s[FS].v->frag_face ||
	    CONDREG(ij_regid[IJ_PERSP_CENTER_RHW], 1);
	OUT_PKT4(ring, REG_A5XX_GRAS_CNTL, 1);
	OUT_RING(ring, CONDREG(ij_regid[IJ_PERSP_PIXEL], A5XX_GRAS_CNTL_IJ_PERSP_PIXEL) |
	    CONDREG(ij_regid[IJ_PERSP_CENTROID], A5XX_GRAS_CNTL_IJ_PERSP_CENTROID) |
	    CONDREG(ij_regid[IJ_PERSP_SAMPLE], A5XX_GRAS_CNTL_IJ_PERSP_SAMPLE) |
	    CONDREG(ij_regid[IJ_LINEAR_CENTROID], A5XX_GRAS_CNTL_IJ_LINEAR_CENTROID) |
	    CONDREG(ij_regid[IJ_LINEAR_SAMPLE], A5XX_GRAS_CNTL_IJ_LINEAR_SAMPLE) |
	    COND(s[FS].v->fragcoord_compmask != 0, A5XX_GRAS_CNTL_COORD_MASK(s[FS].v->fragcoord_compmask)) |
	    COND(lin, A5XX_GRAS_CNTL_IJ_LINEAR_PIXEL));
	OUT_PKT4(ring, REG_A5XX_RB_RENDER_CONTROL0, 2);
	OUT_RING(ring, CONDREG(ij_regid[IJ_PERSP_PIXEL], A5XX_RB_RENDER_CONTROL0_IJ_PERSP_PIXEL) |
	    CONDREG(ij_regid[IJ_PERSP_CENTROID], A5XX_RB_RENDER_CONTROL0_IJ_PERSP_CENTROID) |
	    CONDREG(ij_regid[IJ_PERSP_SAMPLE], A5XX_RB_RENDER_CONTROL0_IJ_PERSP_SAMPLE) |
	    CONDREG(ij_regid[IJ_LINEAR_CENTROID], A5XX_RB_RENDER_CONTROL0_IJ_LINEAR_CENTROID) |
	    CONDREG(ij_regid[IJ_LINEAR_SAMPLE], A5XX_RB_RENDER_CONTROL0_IJ_LINEAR_SAMPLE) |
	    COND(s[FS].v->fragcoord_compmask != 0, A5XX_RB_RENDER_CONTROL0_COORD_MASK(s[FS].v->fragcoord_compmask)) |
	    COND(lin, A5XX_RB_RENDER_CONTROL0_IJ_LINEAR_PIXEL));
	OUT_RING(ring, CONDREG(samp_mask_regid, A5XX_RB_RENDER_CONTROL1_SAMPLEMASK) |
	    COND(s[FS].v->frag_face, A5XX_RB_RENDER_CONTROL1_FACENESS) | CONDREG(samp_id_regid, A5XX_RB_RENDER_CONTROL1_SAMPLEID));
	OUT_PKT4(ring, REG_A5XX_SP_FS_OUTPUT_REG(0), 8);
	for (i = 0; i < 8; i++) {
		OUT_RING(ring, A5XX_SP_FS_OUTPUT_REG_REGID(color_regid[i]) |
		    COND(color_regid[i] & HALF_REG_ID, A5XX_SP_FS_OUTPUT_REG_HALF_PRECISION));
	}
	OUT_PKT4(ring, REG_A5XX_VPC_PACK, 1);
	OUT_RING(ring, A5XX_VPC_PACK_NUMNONPOSVAR(pos_loc) | A5XX_VPC_PACK_PSIZELOC(psize_loc));
	uint32_t vinterp[8], vpsrepl[8];
	memset(vinterp, 0, sizeof(vinterp));
	memset(vpsrepl, 0, sizeof(vpsrepl));
	for (j = -1; (j = ir3_next_varying(s[FS].v, j)) < (int)s[FS].v->inputs_count;) {
		unsigned compmask = s[FS].v->inputs[j].compmask;
		uint32_t inloc = s[FS].v->inputs[j].inloc;
		if (s[FS].v->inputs[j].flat) {
			uint32_t loc = inloc;
			for (i = 0; i < 4; i++) {
				if (compmask & (1 << i)) {
					set_interp_mode(vinterp, loc, 1);
					loc++;
				}
			}
		}
	}
	OUT_PKT4(ring, REG_A5XX_VPC_VARYING_INTERP_MODE(0), 8);
	for (i = 0; i < 8; i++) {
		OUT_RING(ring, vinterp[i]);
	}
	OUT_PKT4(ring, REG_A5XX_VPC_VARYING_PS_REPL_MODE(0), 8);
	for (i = 0; i < 8; i++) {
		OUT_RING(ring, vpsrepl[i]);
	}
	OUT_PKT4(ring, REG_A5XX_GRAS_VS_CL_CNTL, 1);
	OUT_RING(ring, A5XX_GRAS_VS_CL_CNTL_CLIP_MASK(clip_mask) | A5XX_GRAS_VS_CL_CNTL_CULL_MASK(cull_mask));
	OUT_PKT4(ring, REG_A5XX_VPC_CLIP_CNTL, 1);
	OUT_RING(ring, A5XX_VPC_CLIP_CNTL_CLIP_MASK(clip_cull_mask) | A5XX_VPC_CLIP_CNTL_CLIP_DIST_03_LOC(clip0_loc) |
	    A5XX_VPC_CLIP_CNTL_CLIP_DIST_47_LOC(clip1_loc));
	OUT_PKT4(ring, REG_A5XX_PC_CLIP_CNTL, 1);
	OUT_RING(ring, A5XX_PC_CLIP_CNTL_CLIP_MASK(clip_mask));
	if (s[FS].instrlen) {
		emit_shader(ring, &s[FS]);
	}
	OUT_PKT4(ring, REG_A5XX_VFD_CONTROL_1, 5);
	OUT_RING(ring, A5XX_VFD_CONTROL_1_REGID4VTX(vertex_regid) | A5XX_VFD_CONTROL_1_REGID4INST(instance_regid) | 0xfc0000);
	OUT_RING(ring, 0x0000fcfc);
	OUT_RING(ring, 0x0000fcfc);
	OUT_RING(ring, 0x000000fc);
	OUT_RING(ring, 0x00000000);
}

static int
vertex_bufs(struct ring *ring, const struct ir3_shader_variant *vp, const struct swc_vattr *attrs, unsigned nattrs,
    char *err, size_t errlen)
{
	int j = 0;
	for (unsigned i = 0; i < vp->inputs_count; i++) {
		if (vp->inputs[i].sysval || !vp->inputs[i].compmask) {
			continue;
		}
		unsigned want = vp->inputs[i].slot - VERT_ATTRIB_GENERIC0;
		const struct swc_vattr *a = NULL;
		for (unsigned k = 0; k < nattrs; k++) {
			if (attrs[k].attr == want) {
				a = &attrs[k];
			}
		}
		if (!a) {
			snprintf(err, errlen, "the vertex function reads attribute %u, the descriptor has none", want);
			return -1;
		}
		OUT_PKT4(ring, REG_A5XX_VFD_FETCH(j), 4);
		out_addr(ring, a->gpu, 0);
		OUT_RING(ring, a->size);
		OUT_RING(ring, a->stride);
		OUT_PKT4(ring, REG_A5XX_VFD_DECODE(j), 2);
		OUT_RING(ring, A5XX_VFD_DECODE_INSTR_IDX(j) | A5XX_VFD_DECODE_INSTR_FORMAT(a->vfmt) |
		    COND(a->instanced, A5XX_VFD_DECODE_INSTR_INSTANCED) | A5XX_VFD_DECODE_INSTR_SWAP(a->swap) |
		    A5XX_VFD_DECODE_INSTR_UNK30 | COND(!a->isint, A5XX_VFD_DECODE_INSTR_FLOAT));
		OUT_RING(ring, 1);
		OUT_PKT4(ring, REG_A5XX_VFD_DEST_CNTL(j), 1);
		OUT_RING(ring, A5XX_VFD_DEST_CNTL_INSTR_WRITEMASK(vp->inputs[i].compmask) |
		    A5XX_VFD_DEST_CNTL_INSTR_REGID(vp->inputs[i].regid));
		j++;
	}
	OUT_PKT4(ring, REG_A5XX_VFD_CONTROL_0, 1);
	OUT_RING(ring, A5XX_VFD_CONTROL_0_VTXCNT(j));
	return 0;
}

static void
const_user(struct ring *ring, const struct ir3_shader_variant *v, uint32_t regid, uint32_t sizedwords, const uint32_t *dwords)
{
	OUT_PKT7(ring, CP_LOAD_STATE4, 3 + sizedwords);
	OUT_RING(ring, CP_LOAD_STATE4_0_DST_OFF(regid / 4) | CP_LOAD_STATE4_0_STATE_SRC(SS4_DIRECT) |
	    CP_LOAD_STATE4_0_STATE_BLOCK(sb_of(v)) | CP_LOAD_STATE4_0_NUM_UNIT(sizedwords / 4));
	OUT_RING(ring, CP_LOAD_STATE4_1_EXT_SRC_ADDR(0) | CP_LOAD_STATE4_1_STATE_TYPE(ST4_CONSTANTS));
	OUT_RING(ring, CP_LOAD_STATE4_2_EXT_SRC_ADDR_HI(0));
	for (uint32_t i = 0; i < sizedwords; i++) {
		OUT_RING(ring, dwords ? dwords[i] : 0);
	}
}

static void
const_indirect(struct ring *ring, const struct ir3_shader_variant *v, uint32_t regid, uint64_t gpu, uint32_t sizedwords)
{
	OUT_PKT7(ring, CP_LOAD_STATE4, 3);
	OUT_RING(ring, CP_LOAD_STATE4_0_DST_OFF(regid / 4) | CP_LOAD_STATE4_0_STATE_SRC(SS4_INDIRECT) |
	    CP_LOAD_STATE4_0_STATE_BLOCK(sb_of(v)) | CP_LOAD_STATE4_0_NUM_UNIT(sizedwords / 4));
	out_addr(ring, gpu, CP_LOAD_STATE4_1_STATE_TYPE(ST4_CONSTANTS));
}

/* One stage's constants: zeros over constlen first (driver params and anything not supplied read 0), then the UBO
 * ranges ir3 pushed (from the bound buffers, or the shader's own constant data), the UBO pointers, the immediates. */
static int
stage_consts(struct ring *ring, const struct ir3_shader_variant *v, uint64_t code, const struct swc_buf *bufs, unsigned nbufs,
    char *err, size_t errlen)
{
	const struct ir3_const_state *cs = ir3_const_state(v);
	const struct ir3_ubo_analysis_state *state = &cs->ubo_state;
	if (v->constlen == 0) {
		return 0;
	}
	const_user(ring, v, 0, v->constlen * 4, NULL);
	for (unsigned i = 0; i < state->num_enabled; i++) {
		unsigned ubo = state->range[i].ubo.block;
		uint32_t size = state->range[i].end - state->range[i].start;
		if (16 * v->constlen <= state->range[i].offset) {
			continue;
		}
		size = MIN2(size, (16 * v->constlen) - state->range[i].offset);
		if (size == 0) {
			continue;
		}
		uint64_t base;
		if (ubo == cs->consts_ubo.idx) {
			base = code + v->info.constant_data_offset;
		} else if (ubo < nbufs && bufs[ubo].gpu) {
			if (state->range[i].start + size > bufs[ubo].size) {
				size = bufs[ubo].size > state->range[i].start ? (bufs[ubo].size - state->range[i].start) & ~15u : 0;
			}
			base = bufs[ubo].gpu;
		} else {
			snprintf(err, errlen, "stage %d reads buffer %u, none bound", v->type, ubo);
			return -1;
		}
		if (size) {
			const_indirect(ring, v, state->range[i].offset / 4, base + state->range[i].start, size / 4);
		}
	}
	if (ir3_const_can_upload(&cs->allocs, IR3_CONST_ALLOC_UBO_PTRS, v->constlen) && cs->num_ubos) {
		uint32_t offset = cs->allocs.consts[IR3_CONST_ALLOC_UBO_PTRS].offset_vec4 * 4;
		uint32_t anum = (cs->num_ubos + 1) & ~1u;
		OUT_PKT7(ring, CP_LOAD_STATE4, 3 + 2 * anum);
		OUT_RING(ring, CP_LOAD_STATE4_0_DST_OFF(offset / 4) | CP_LOAD_STATE4_0_STATE_SRC(SS4_DIRECT) |
		    CP_LOAD_STATE4_0_STATE_BLOCK(sb_of(v)) | CP_LOAD_STATE4_0_NUM_UNIT(anum / 2));
		OUT_RING(ring, CP_LOAD_STATE4_1_EXT_SRC_ADDR(0) | CP_LOAD_STATE4_1_STATE_TYPE(ST4_CONSTANTS));
		OUT_RING(ring, CP_LOAD_STATE4_2_EXT_SRC_ADDR_HI(0));
		for (uint32_t i = 0; i < anum; i++) {
			uint64_t a = 0;
			if (i < cs->num_ubos) {
				a = (int)i == cs->consts_ubo.idx ? code + v->info.constant_data_offset : i < nbufs ? bufs[i].gpu : 0;
			}
			out_addr(ring, a, 0);
		}
	}
	uint32_t base = cs->allocs.max_const_offset_vec4;
	int size = DIV_ROUND_UP(cs->immediates_count, 4);
	size = MIN2(size + (int)base, (int)v->constlen) - (int)base;
	if (size > 0) {
		const_user(ring, v, base * 4, size * 4, cs->immediates);
	}
	return 0;
}

uint32_t
swc_emit_draw(const struct swc_shader *vs, const struct swc_shader *fs, uint64_t vs_code, uint64_t fs_code,
    const struct swc_vattr *attrs, unsigned nattrs, const struct swc_buf *vbufs, const struct swc_buf *fbufs, unsigned nbufs,
    uint32_t *out, uint32_t cap, char *err, size_t errlen)
{
	if (!vs || !fs || vs->stage != 0 || fs->stage != 1) {
		snprintf(err, errlen, "needs a vertex and a fragment function");
		return 0;
	}
	struct ring r = { out, 0, cap, 0 };
	struct stage s[2];
	memset(s, 0, sizeof(s));
	s[VS].v = vs->v;
	s[VS].code = vs_code;
	s[FS].v = fs->v;
	s[FS].code = fs_code;
	program_emit(&r, s);
	if (vertex_bufs(&r, vs->v, attrs, nattrs, err, errlen) ||
	    stage_consts(&r, vs->v, vs_code, vbufs, nbufs, err, errlen) ||
	    stage_consts(&r, fs->v, fs_code, fbufs, nbufs, err, errlen)) {
		return 0;
	}
	if (r.over) {
		snprintf(err, errlen, "draw state needs %u dwords, room for %u", r.n, cap);
		return 0;
	}
	return r.n;
}
