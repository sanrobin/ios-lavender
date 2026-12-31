/*
 * swcomp: AIR to Adreno 5xx machine code on the phone (swcomp.h). The order of
 * the passes is Mesa's ir3_cmdline.c with hakios's AIR mode (both MIT).
 */
#include "swcomp.h"

#include <math.h>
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
#include "util/blob.h"
#include "util/half_float.h"
#include "util/mesa-sha1.h"
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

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
	v->const_state->consts_ubo.idx = -1;    /* none: 0 took [[buffer(0)]] for the shader's own constants */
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
	uint32_t texs, samps;                   /* the slots the optimised shader reads */
	uint32_t inlines;                       /* samplers the shader declares itself (constexpr): their state */
	struct swc_sampler inline_samp[SWC_SAMPS];
	int fetch;                              /* the slot the render target is read through ([[color(0)]]); -1: not read */
	int cached;                             /* came from the card, not from the compiler */
	int null_tex;                           /* the slot of air.get_null_texture_*; -1: none */
	uint8_t dim[SWC_TEXS];                  /* enum glsl_sampler_dim */
	uint32_t arrays;                        /* the slots read as arrays */
	uint32_t zflags;                        /* swc_shader_depth */
	/* a kernel's: */
	uint32_t ssbos, imgs;                   /* buffers written (or read) as SSBOs: slots 0..ssbos-1; the images used, a bit each */
	uint8_t idim[SWC_TEXS];                 /* enum glsl_sampler_dim of an image */
	uint32_t iarrays;
	int rt;                                 /* the constant buffer of what only the dispatch knows (swc_runtime); -1: none */
	uint32_t tg_base, tg_args, tg_static;   /* threadgroup memory: where [[threadgroup(0)]] starts, how many such arguments */
	uint32_t naddr, addr[8];                /* the buffers whose addresses the shader compares */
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
 * Derivatives and implicit-lod samples read the other pixels of a 2x2 block,
 * also those outside the triangle. nir_shader_gather_info finds this out, but
 * it does not run on this path, and without it the pixels outside are dead:
 * antialiased edges went wrong in every block a triangle edge crosses.
 */
static bool
wants_quads(nir_shader *nir)
{
	nir_foreach_function_impl(impl, nir) {
		nir_foreach_block(block, impl) {
			nir_foreach_instr(in, block) {
				if (in->type == nir_instr_type_tex && nir_tex_instr_has_implicit_derivative(nir_instr_as_tex(in))) {
					return true;
				}
				if (in->type != nir_instr_type_intrinsic) {
					continue;
				}
				switch (nir_instr_as_intrinsic(in)->intrinsic) {
				case nir_intrinsic_ddx: case nir_intrinsic_ddx_fine: case nir_intrinsic_ddx_coarse:
				case nir_intrinsic_ddy: case nir_intrinsic_ddy_fine: case nir_intrinsic_ddy_coarse:
					return true;
				default:
					break;
				}
			}
		}
	}
	return false;
}

/*
 * A half4 varying: SP_VS_OUT_REG names full registers only, so a vertex
 * output left in hr0.x is sent as r0.x (QuartzCore's flat colours came out
 * as the vertex position). The fragment side reads halves from a full
 * varying by itself (bary.f into a half register).
 */
static bool
widen_output(nir_builder *b, nir_intrinsic_instr *in, void *data)
{
	(void)data;
	if (in->intrinsic != nir_intrinsic_store_output || nir_src_bit_size(in->src[0]) != 16) {
		return false;
	}
	b->cursor = nir_before_instr(&in->instr);
	nir_alu_type t = nir_alu_type_get_base_type(nir_intrinsic_src_type(in));
	nir_def *v = in->src[0].ssa;
	v = t == nir_type_int ? nir_i2i32(b, v) : t == nir_type_uint ? nir_u2u32(b, v) : nir_f2f32(b, v);
	nir_src_rewrite(&in->src[0], v);
	nir_intrinsic_set_src_type(in, t | 32);
	return true;
}

/*
 * The fragment side of the same for a flat half (alpha in Photos' fragment_main): ldlv has only a 32-bit type here, and
 * into a half register it would keep a part of the bits. Read whole, then made smaller.
 */
static bool
widen_flat_input(nir_builder *b, nir_intrinsic_instr *in, void *data)
{
	(void)data;
	if (in->intrinsic != nir_intrinsic_load_input || in->def.bit_size != 16) {
		return false;
	}
	b->cursor = nir_after_instr(&in->instr);
	const nir_alu_type t = nir_alu_type_get_base_type(nir_intrinsic_dest_type(in));
	in->def.bit_size = 32;
	nir_intrinsic_set_dest_type(in, t | 32);
	nir_def *v = t == nir_type_int || t == nir_type_uint ? nir_u2u16(b, &in->def) : nir_f2f16(b, &in->def);
	nir_def_rewrite_uses_after(&in->def, v, v->parent_instr);
	return true;
}

/* [[point_coord]] (SpriteKit's particles): the varying the VPC fills with the place inside a point (see vpsrepl) */
static bool
point_coord_input(nir_builder *b, nir_intrinsic_instr *in, void *data)
{
	nir_variable **v = data;
	if (in->intrinsic != nir_intrinsic_load_point_coord) {
		return false;
	}
	if (!*v) {
		*v = nir_create_variable_with_location(b->shader, nir_var_shader_in, VARYING_SLOT_PNTC, glsl_vec2_type());
		(*v)->data.interpolation = INTERP_MODE_SMOOTH;
	}
	b->cursor = nir_before_instr(&in->instr);
	nir_def_replace(&in->def, nir_load_var(b, *v));
	return true;
}

/*
 * QuartzCore's uber shader samples with bias(lod_bias), and lod_bias is NaN when the pipeline has none
 * (fc_has_lod_bias 0): a constant NaN bias means no bias. What the a5xx does with a NaN there is not known.
 */
static void
drop_nan_bias(nir_shader *nir)
{
	nir_foreach_function_impl(impl, nir) {
		nir_foreach_block(block, impl) {
			nir_foreach_instr(instr, block) {
				if (instr->type != nir_instr_type_tex) {
					continue;
				}
				nir_tex_instr *t = nir_instr_as_tex(instr);
				int i = nir_tex_instr_src_index(t, nir_tex_src_bias);
				if (t->op == nir_texop_txb && i >= 0 && nir_src_is_const(t->src[i].src) &&
				    isnan(nir_src_as_float(t->src[i].src))) {
					nir_tex_instr_remove_src(t, i);
					t->op = nir_texop_tex;
				}
			}
		}
	}
}

/*
 * A buffer the shader only reads, indexed or too long for a constant one,
 * comes as an SSBO. On a5xx ir3 reads a UBO through its address too (ldg),
 * and that needs no descriptor: any stage may have it.
 */
static bool
ssbo_read_as_ubo(nir_builder *b, nir_intrinsic_instr *in, void *data)
{
	nir_shader *nir = data;
	if (in->intrinsic != nir_intrinsic_load_ssbo || !nir_src_is_const(in->src[0]) || nir_src_as_uint(in->src[0]) >= SWC_BUFS) {
		return false;
	}
	b->cursor = nir_before_instr(&in->instr);
	nir_def *v = nir_load_ubo(b, in->def.num_components, in->def.bit_size, in->src[0].ssa, in->src[1].ssa,
	    .align_mul = nir_intrinsic_align_mul(in), .align_offset = nir_intrinsic_align_offset(in), .range_base = 0, .range = ~0u);
	nir->info.num_ubos = MAX2(nir->info.num_ubos, nir_src_as_uint(in->src[0]) + 1);
	nir_def_replace(&in->def, v);
	return true;
}
static nir_mem_access_size_align
whole_words(nir_intrinsic_op op, uint8_t bytes, uint8_t bits, uint32_t mul, uint32_t off, bool konst, enum gl_access_qualifier acc,
    const void *data)
{
	(void)op; (void)mul; (void)off; (void)konst; (void)acc; (void)data;
	if (bits >= 32) {
		return (nir_mem_access_size_align) { .num_components = bytes / 4 > 4 ? 4 : bytes / 4, .bit_size = 32, .align = 4 };
	}
	return (nir_mem_access_size_align) { .num_components = (uint8_t)MIN2(DIV_ROUND_UP(bytes, 4), 4), .bit_size = 32, .align = 4 };
}

/*
 * What swc_emit_draw does not bind yet (anything but constant buffers, plain textures and samplers), and the texture
 * and sampler slots used. Asked of the optimised shader, not of the module's argument list: QuartzCore's uber
 * shaders declare every texture and buffer, and the function constants decide which are used.
 */
static int
kernel_intrinsic(nir_intrinsic_instr *in, struct swc_shader *s, char *err, size_t errlen)
{
	const char *n = nir_intrinsic_infos[in->intrinsic].name;
	if (strstr(n, "image")) {
		if (strstr(n, "bindless") || !nir_src_is_const(in->src[0]) || nir_src_as_uint(in->src[0]) >= SWC_TEXS) {
			snprintf(err, errlen, "%s of a texture chosen at run time: not served", n);
			return 1;
		}
		unsigned i = nir_src_as_uint(in->src[0]);
		s->imgs |= 1u << i;
		s->idim[i] = (uint8_t)nir_intrinsic_image_dim(in);
		s->iarrays |= (uint32_t)nir_intrinsic_image_array(in) << i;
		if (s->idim[i] != GLSL_SAMPLER_DIM_2D && s->idim[i] != GLSL_SAMPLER_DIM_3D && s->idim[i] != GLSL_SAMPLER_DIM_1D) {
			snprintf(err, errlen, "%s of a texture that is not 1D, 2D or 3D: not served", n);
			return 1;
		}
		return 0;
	}
	/* no lane-to-lane operations: ir3 has them for later GPUs only */
	static const char *const no[] = { "global", "subgroup", "reduce", "scan", "ballot", "vote", "shuffle", "quad_", "scratch", "invocation" };
	for (unsigned i = 0; i < ARRAY_SIZE(no); i++) {
		if (strstr(n, no[i]) && !strstr(n, "local_invocation") && !strstr(n, "global_invocation") && !strstr(n, "load_global_size")) {
			snprintf(err, errlen, "uses %s: not served", n);
			return 1;
		}
	}
	return 0;
}

/*
 * What only the dispatch knows, for a kernel: words 0..23 as nir_air.h's
 * RUNTIME CONSTANTS, word 24 a bit for each image whose pixels lie blue
 * first (BGRA8Unorm): a5xx's image descriptor has no component order, so the
 * shader turns red and blue around itself.
 */
enum { RT_WORDS = 32, RT_BGR = 24 };
static bool
image_order(nir_builder *b, nir_intrinsic_instr *in, void *data)
{
	const struct swc_shader *s = data;
	if (in->intrinsic != nir_intrinsic_image_store || !nir_src_is_const(in->src[0]) || nir_src_bit_size(in->src[3]) < 16 ||
	    in->src[3].ssa->num_components != 4) {
		return false;
	}
	b->cursor = nir_before_instr(&in->instr);
	nir_def *w = nir_load_ubo(b, 1, 32, nir_imm_int(b, s->rt), nir_imm_int(b, 4 * RT_BGR), .align_mul = 4, .range_base = 4 * RT_BGR, .range = 4);
	nir_def *c = in->src[3].ssa, *t = nir_ine_imm(b, nir_iand_imm(b, w, 1u << nir_src_as_uint(in->src[0])), 0);
	nir_src_rewrite(&in->src[3], nir_vec4(b, nir_bcsel(b, t, nir_channel(b, c, 2), nir_channel(b, c, 0)), nir_channel(b, c, 1),
	    nir_bcsel(b, t, nir_channel(b, c, 0), nir_channel(b, c, 2)), nir_channel(b, c, 3)));
	return true;
}

static int
unserved(nir_shader *nir, struct swc_shader *s, char *err, size_t errlen)
{
	nir_foreach_function_impl(impl, nir) {
		nir_foreach_block(block, impl) {
			nir_foreach_instr(instr, block) {
				if (instr->type == nir_instr_type_tex) {
					nir_tex_instr *t = nir_instr_as_tex(instr);
					unsigned ti = t->texture_index, si = t->sampler_index;
					int null = (int)ti == s->null_tex;
					if (ti >= SWC_TEXS || nir_tex_instr_src_index(t, nir_tex_src_texture_offset) >= 0 ||
					    nir_tex_instr_src_index(t, nir_tex_src_sampler_offset) >= 0 ||
					    nir_tex_instr_src_index(t, nir_tex_src_texture_handle) >= 0) {
						snprintf(err, errlen, "texture %u, or one chosen at run time: not served", ti);
						return 1;
					}
					(void)null;
					if ((t->is_array && t->sampler_dim != GLSL_SAMPLER_DIM_2D) || (t->sampler_dim != GLSL_SAMPLER_DIM_2D &&
					    t->sampler_dim != GLSL_SAMPLER_DIM_3D && t->sampler_dim != GLSL_SAMPLER_DIM_1D &&
					    t->sampler_dim != GLSL_SAMPLER_DIM_CUBE)) {
						snprintf(err, errlen, "texture %u is not a 1D, 2D, 2D array, 3D or cube one: not served", ti);
						return 1;
					}
					if ((s->texs >> ti & 1) && (s->dim[ti] != t->sampler_dim || (s->arrays >> ti & 1) != t->is_array)) {
						snprintf(err, errlen, "texture %u read as two types: not served", ti);
						return 1;
					}
					s->texs |= 1u << ti;
					s->dim[ti] = (uint8_t)t->sampler_dim;
					s->arrays |= (uint32_t)t->is_array << ti;
					if (nir_tex_instr_need_sampler(t)) {
						if (si >= SWC_SAMPS) {
							snprintf(err, errlen, "sampler %u: not served", si);
							return 1;
						}
						s->samps |= 1u << si;
					}
					continue;
				}
				if (instr->type != nir_instr_type_intrinsic) {
					continue;
				}
				if (nir->info.stage == MESA_SHADER_COMPUTE) {
					if (kernel_intrinsic(nir_instr_as_intrinsic(instr), s, err, errlen)) {
						return 1;
					}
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

/*
 * Metal's [[color(0)]] argument: the pixel as it is in the render target now.
 * Apple's GPUs read their tile memory; a5xx has nothing like it (Mesa's
 * nir_lower_fb_read is for a6xx, here it read zeros: every frame of the
 * window server ended black). Rendering bypasses the tile memory, so the
 * target is a texture like any other, read at the pixel's own place; every
 * draw flushes the colour cache first. A primitive that covers a pixel its
 * own draw has written already sees the older value.
 */
static bool
fetch_as_texture(nir_shader *nir, int *slot)
{
	uint32_t used = 0;
	bool ok = true;
	nir_function_impl *impl = nir_shader_get_entrypoint(nir);
	nir_foreach_block(block, impl) {
		nir_foreach_instr(instr, block) {
			if (instr->type == nir_instr_type_tex && nir_instr_as_tex(instr)->texture_index < 32) {
				used |= 1u << nir_instr_as_tex(instr)->texture_index;
			}
		}
	}
	int k = ffs(~used) - 1;
	if (k < 0 || k >= SWC_TEXS) {
		return false;
	}
	nir_builder b = nir_builder_create(impl);
	nir_foreach_block(block, impl) {
		nir_foreach_instr_safe(instr, block) {
			if (instr->type != nir_instr_type_intrinsic) {
				continue;
			}
			nir_intrinsic_instr *in = nir_instr_as_intrinsic(instr);
			if (in->intrinsic != nir_intrinsic_load_output) {
				continue;
			}
			if (nir_intrinsic_io_semantics(in).location != FRAG_RESULT_DATA0) {
				ok = false;
				continue;
			}
			b.cursor = nir_before_instr(instr);
			nir_tex_instr *t = nir_tex_instr_create(nir, 2);
			t->op = nir_texop_txf;
			t->sampler_dim = GLSL_SAMPLER_DIM_2D;
			t->coord_components = 2;
			t->dest_type = nir_type_float32;
			t->texture_index = (unsigned)k;
			t->src[0] = nir_tex_src_for_ssa(nir_tex_src_coord, nir_f2i32(&b, nir_trim_vector(&b, nir_load_frag_coord(&b), 2)));
			t->src[1] = nir_tex_src_for_ssa(nir_tex_src_lod, nir_imm_int(&b, 0));
			nir_def_init(&t->instr, &t->def, 4, 32);
			nir_builder_instr_insert(&b, &t->instr);
			nir_def *v = nir_channels(&b, &t->def, nir_component_mask(in->def.num_components) << nir_intrinsic_component(in));
			if (in->def.bit_size == 16) {
				v = nir_f2f16(&b, v);
			}
			nir_def_replace(&in->def, v);
			*slot = k;
		}
	}
	BITSET_SET(nir->info.system_values_read, SYSTEM_VALUE_FRAG_COORD);
	nir->info.fs.uses_fbfetch_output = false;
	nir->info.outputs_read = 0;
	nir_metadata_preserve(impl, nir_metadata_control_flow);
	return ok;
}

/*
 * Compiled shaders are kept in files, one a shader: compiling one takes the
 * phone a large part of a second. The name is a hash of the function's
 * bitcode, its constants and this build of the compiler; the body ends in a
 * hash of itself, so a torn or damaged file is only a miss. SWC_CACHE names
 * another directory (the PC test), an empty one turns the cache off.
 */
#define CACHE_DIR "/private/var/sweet-shaders"
struct cache_head {
	uint32_t magic, size;                   /* bytes after the head */
	uint8_t sum[20];
};
#define CACHE_MAGIC 0x31637773u

static const char *cache_dir = CACHE_DIR;
void
swc_cache_dir(const char *dir)
{
	cache_dir = dir;
}

static void
cache_path(char *out, size_t n, const void *bitcode, size_t size, const struct air_constant_value *cv, unsigned ncv, unsigned gpu_id)
{
	const char *dir = getenv("SWC_CACHE");
	dir = dir ? dir : cache_dir;
	out[0] = 0;
	if (!dir[0]) {
		return;
	}
	static const char build[] = __DATE__ " " __TIME__;
	struct mesa_sha1 ctx;
	uint8_t sum[20];
	char hex[41];
	_mesa_sha1_init(&ctx);
	_mesa_sha1_update(&ctx, build, sizeof(build));
	_mesa_sha1_update(&ctx, &gpu_id, sizeof(gpu_id));
	_mesa_sha1_update(&ctx, bitcode, size);
	for (unsigned i = 0; i < ncv; i++) {
		const uint32_t head[2] = { cv[i].index, cv[i].supplied };
		_mesa_sha1_update(&ctx, head, sizeof(head));
		if (cv[i].supplied) {
			_mesa_sha1_update(&ctx, &cv[i].bits, sizeof(cv[i].bits));
			_mesa_sha1_update(&ctx, cv[i].more, sizeof(cv[i].more));
		}
	}
	_mesa_sha1_final(&ctx, sum);
	_mesa_sha1_format(hex, sum);
	snprintf(out, n, "%s/%s", dir, hex);
}

static struct swc_shader *
cache_load(void *mem, const char *path, struct ir3_compiler *compiler)
{
	int fd = path[0] ? open(path, O_RDONLY | O_CLOEXEC) : -1;
	struct cache_head h;
	uint8_t sum[20], *b = NULL;
	if (fd < 0) {
		return NULL;
	}
	if (read(fd, &h, sizeof(h)) == (ssize_t)sizeof(h) && h.magic == CACHE_MAGIC && h.size > sizeof(struct swc_shader) &&
	    h.size < (4u << 20) && (b = ralloc_size(mem, h.size)) != NULL && read(fd, b, h.size) != (ssize_t)h.size) {
		b = NULL;
	}
	close(fd);
	if (!b) {
		return NULL;
	}
	_mesa_sha1_compute(b, h.size, sum);
	if (memcmp(sum, h.sum, sizeof(sum)) != 0) {
		return NULL;
	}
	struct swc_shader *s = rzalloc_size(mem, sizeof(*s));
	memcpy(s, b, sizeof(*s));
	struct blob_reader r;
	blob_reader_init(&r, b + sizeof(*s), h.size - sizeof(*s));
	s->v = ir3_retrieve_variant(&r, compiler, mem);
	if (r.overrun || s->v->info.size != s->ndwords * 4) {
		return NULL;
	}
	s->mem = mem;
	s->shader = NULL;
	s->code = s->v->bin;
	s->cached = 1;
	return s;
}

static void
cache_store(const char *path, const struct swc_shader *s)
{
	char tmp[240];
	if (!path[0] || s->v->bin == NULL) {
		return;
	}
	struct swc_shader c = *s;
	c.mem = NULL;
	c.shader = NULL;
	c.v = NULL;
	c.code = NULL;
	struct blob b;
	blob_init(&b);
	blob_write_bytes(&b, &c, sizeof(c));
	struct ir3_shader_variant v = *s->v;
	v.binning = &v;                         /* ir3_store_variant wants one for a vertex shader; none is made, none is used */
	ir3_store_variant(&b, &v);
	struct cache_head h = { .magic = CACHE_MAGIC, .size = (uint32_t)b.size };
	_mesa_sha1_compute(b.data, b.size, h.sum);
	snprintf(tmp, sizeof(tmp), "%s.%d", path, (int)getpid());
	int fd = b.out_of_memory ? -1 : open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (fd < 0) {
		char dir[200];
		snprintf(dir, sizeof(dir), "%s", path);
		*strrchr(dir, '/') = 0;
		if (!b.out_of_memory && mkdir(dir, 0777) == 0) {
			chmod(dir, 0777);               /* the window server and the apps run as mobile */
			fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
		}
	}
	if (fd >= 0) {
		int ok = write(fd, &h, sizeof(h)) == (ssize_t)sizeof(h) && write(fd, b.data, b.size) == (ssize_t)b.size;
		if (!ok || rename(tmp, path) != 0) {
			unlink(tmp);
		} else {
			fsync(fd);      /* onto the card now: after an abrupt restart the window server had to compile all again (boot 381) */
		}
		close(fd);
	}
	blob_finish(&b);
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
	char path[200];
	cache_path(path, sizeof(path), bitcode, bitcode_size, cv, ncv, gpu_id);
	struct swc_shader *hit = cache_load(mem, path, compiler);
	if (hit) {
		return hit;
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
	if (stage == MESA_SHADER_FRAGMENT) {
		nir_variable *place = NULL;
		NIR_PASS(_, nir, nir_shader_intrinsics_pass, point_coord_input, nir_metadata_control_flow, &place);
	}
	NIR_PASS(_, nir, nir_lower_io, nir_var_shader_in | nir_var_shader_out, ir3_glsl_type_size,
	    nir_lower_io_use_interpolated_input_intrinsics);
	struct swc_shader slots;
	memset(&slots, 0, sizeof(slots));
	slots.null_tex = -1;
	slots.fetch = -1;
	slots.rt = info.threadgroup_bases_ubo ? (int)info.threadgroup_bases_ubo - 1 : -1;
	if (stage == MESA_SHADER_COMPUTE) {
		/*
		 * Metal gives the group's size with the dispatch. ir3 would take
		 * a size it does not know for more than 512 threads and pair the
		 * waves; swc_emit_compute refuses such groups, so it is told of
		 * a small one. The shader reads the real size as a parameter.
		 */
		slots.tg_base = info.threadgroup_arg_base;
		slots.tg_args = info.has_threadgroup_arg ? MAX2(info.num_threadgroup_args, 1) : 0;
		slots.tg_static = nir->info.shared_size;
		slots.naddr = MIN2(info.num_runtime_addresses, 8);
		memcpy(slots.addr, info.runtime_address_bindings, sizeof(slots.addr));
		if (nir->info.num_images) {
			if (slots.rt < 0) {
				slots.rt = nir->info.num_ubos;
			}
			bool any = false;
			NIR_PASS(any, nir, nir_shader_intrinsics_pass, image_order, nir_metadata_control_flow, &slots);
			if (any) {
				nir->info.num_ubos = MAX2(nir->info.num_ubos, slots.rt + 1);
			} else if (!info.threadgroup_bases_ubo) {
				slots.rt = -1;
			}
		}
		if (nir->info.num_ubos > SWC_BUFS + 2 || nir->info.num_ssbos > SWC_BUFS) {
			snprintf(err, errlen, "%u constant and %u other buffers: not served", nir->info.num_ubos, nir->info.num_ssbos);
			ralloc_free(mem);
			return NULL;
		}
	}
	const struct ir3_shader_nir_options nopts = { 0 };
	if (stage != MESA_SHADER_COMPUTE) {
		ir3_nir_lower_io_to_temporaries(nir);
	}
	if (stage == MESA_SHADER_VERTEX) {
		NIR_PASS(_, nir, nir_shader_intrinsics_pass, widen_output, nir_metadata_control_flow, NULL);
	} else if (stage == MESA_SHADER_FRAGMENT) {
		NIR_PASS(_, nir, nir_shader_intrinsics_pass, widen_flat_input, nir_metadata_control_flow, NULL);
	}
	ir3_finalize_nir(compiler, &nopts, nir);
	bool ubos = false;
	if (stage != MESA_SHADER_COMPUTE) {     /* a kernel may read what it wrote */
		NIR_PASS(ubos, nir, nir_shader_intrinsics_pass, ssbo_read_as_ubo, nir_metadata_control_flow, nir);
	}
	if (ubos) {
		const nir_lower_mem_access_bit_sizes_options words = { .callback = whole_words, .modes = nir_var_mem_ubo };
		NIR_PASS(_, nir, nir_lower_mem_access_bit_sizes, &words);
		NIR_PASS(_, nir, nir_opt_algebraic);
		NIR_PASS(_, nir, nir_opt_constant_folding);
		NIR_PASS(_, nir, nir_opt_dce);
	}
	drop_nan_bias(nir);
	if (stage == MESA_SHADER_FRAGMENT) {
		nir->info.fs.needs_quad_helper_invocations = wants_quads(nir);
	}
	if (stage == MESA_SHADER_FRAGMENT && nir->info.fs.uses_fbfetch_output && !fetch_as_texture(nir, &slots.fetch)) {
		snprintf(err, errlen, "reads the render target, and no texture slot is free (or it is not target 0): not served");
		ralloc_free(mem);
		return NULL;
	}
	for (unsigned i = 0; i < info.num_resources; i++) {
		const struct air_resource *r = &info.resources[i];
		if (r->kind == AIR_RESOURCE_TEXTURE && r->null_texture) {
			slots.null_tex = (int)r->index;
		}
	}
	if (unserved(nir, &slots, err, errlen)) {
		ralloc_free(mem);
		return NULL;
	}
	for (unsigned i = 0; i < info.num_resources; i++) {
		const struct air_resource *r = &info.resources[i];
		if (r->kind != AIR_RESOURCE_SAMPLER || !r->inline_sampler || r->index >= SWC_SAMPS || !(slots.samps >> r->index & 1)) {
			continue;
		}
		/* AIR's address modes in Metal's API numbers: zero, edge, repeat, mirrored repeat, border */
		static const uint8_t mode[8] = { 4, 0, 2, 3, 5, 0xff, 0xff, 0xff };
		const struct swc_sampler_desc sd = {
			.min_filter = MIN2(r->sampler.min_filter, 1), .mag_filter = MIN2(r->sampler.mag_filter, 1),    /* 2, bicubic: linear here */
			.mip_filter = r->sampler.mip_filter,
			.address = { mode[r->sampler.address[0] & 7], mode[r->sampler.address[1] & 7], mode[r->sampler.address[2] & 7] },
			.anisotropy = r->sampler.max_anisotropy, .pixel_coord = r->sampler.pixel_coord, .border = r->sampler.border_color,
			.lod_min = _mesa_half_to_float(r->sampler.lod_min), .lod_max = _mesa_half_to_float(r->sampler.lod_max),
		};
		if (!swc_sampler_state(&sd, &slots.inline_samp[r->index])) {
			snprintf(err, errlen, "its own sampler %u (%#llx): not served", r->index, (unsigned long long)r->sampler_state);
			ralloc_free(mem);
			return NULL;
		}
		slots.inlines |= 1u << r->index;
	}
	if (stage == MESA_SHADER_COMPUTE) {
		slots.ssbos = nir->info.num_ssbos;
		nir->info.workgroup_size_variable = false;
		nir->info.workgroup_size[0] = nir->info.workgroup_size[1] = nir->info.workgroup_size[2] = 1;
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
	v->const_state->consts_ubo.idx = -1;    /* none: 0 took [[buffer(0)]] for the shader's own constants */
	v->num_ssbos = nir->info.num_ssbos;     /* the rest of Mesa's alloc_variant that a5xx looks at */
	v->num_ibos = nir->info.num_ssbos + nir->info.num_images;
	if (stage == MESA_SHADER_FRAGMENT) {
		v->fs.early_fragment_tests = nir->info.fs.early_fragment_tests;
		v->fs.color_is_dual_source = nir->info.fs.color_is_dual_source;
	}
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
	v->bin = bin;                           /* ir3_store_variant reads it here */
	struct swc_shader *s = bin ? rzalloc_size(mem, sizeof(*s)) : NULL;
	if (!s) {
		snprintf(err, errlen, "ir3 assemble failed");
		ralloc_free(mem);
		return NULL;
	}
	if (getenv("SWC_DISASM")) {
		ir3_shader_disasm(v, bin, stdout);
	}
	*s = slots;
	s->mem = mem;
	s->shader = shader;
	s->v = v;
	s->code = bin;
	s->ndwords = v->info.size / 4;
	/* Mesa fd5_emit.c: fragment depth, discard or no early test: the test comes after the shader */
	s->zflags = stage == MESA_SHADER_FRAGMENT && (v->no_earlyz || v->has_kill || v->writes_pos) ? 1u | (v->fragcoord_compmask ? 2u : 0) : 0;
	s->stage = stage == MESA_SHADER_VERTEX ? 0 : stage == MESA_SHADER_FRAGMENT ? 1 : stage == MESA_SHADER_COMPUTE ? 2 : -1;
	cache_store(path, s);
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
	return (uint32_t)snprintf(t, n, "%sstage %d, %u instrs, instrlen %u, regs %d/%d, constlen %u, in %u out %u, tex %x samp %x",
	    s->cached ? "(cache) " : "", s->stage, v->info.instrs_count, v->instrlen, v->info.max_reg + 1, v->info.max_half_reg + 1, v->constlen,
	    v->inputs_count, v->outputs_count, s->texs, s->samps);
}

uint32_t
swc_shader_depth(const struct swc_shader *s)
{
	return s->zflags;
}

int
swc_shader_fetch(const struct swc_shader *s)
{
	return s->stage == 1 ? s->fetch : -1;
}

void
swc_shader_slots(const struct swc_shader *s, uint32_t *texs, uint32_t *samps)
{
	*texs = s->texs;
	*samps = s->samps;
}

int
swc_vertex_format(uint32_t mtl, struct swc_vattr *a)
{
	/* by MTLVertexFormat; the format + 1, 0: none */
	static const struct { uint8_t fmt, isint, swap; } f[54] = {
		[1] = { VFMT5_8_8_UINT + 1, 1, 0 },
		[2] = { VFMT5_8_8_8_UINT + 1, 1, 0 },
		[3] = { VFMT5_8_8_8_8_UINT + 1, 1, 0 },
		[4] = { VFMT5_8_8_SINT + 1, 1, 0 },
		[5] = { VFMT5_8_8_8_SINT + 1, 1, 0 },
		[6] = { VFMT5_8_8_8_8_SINT + 1, 1, 0 },
		[7] = { VFMT5_8_8_UNORM + 1, 0, 0 },
		[8] = { VFMT5_8_8_8_UNORM + 1, 0, 0 },
		[9] = { VFMT5_8_8_8_8_UNORM + 1, 0, 0 },
		[10] = { VFMT5_8_8_SNORM + 1, 0, 0 },
		[11] = { VFMT5_8_8_8_SNORM + 1, 0, 0 },
		[12] = { VFMT5_8_8_8_8_SNORM + 1, 0, 0 },
		[13] = { VFMT5_16_16_UINT + 1, 1, 0 },
		[14] = { VFMT5_16_16_16_UINT + 1, 1, 0 },
		[15] = { VFMT5_16_16_16_16_UINT + 1, 1, 0 },
		[16] = { VFMT5_16_16_SINT + 1, 1, 0 },
		[17] = { VFMT5_16_16_16_SINT + 1, 1, 0 },
		[18] = { VFMT5_16_16_16_16_SINT + 1, 1, 0 },
		[19] = { VFMT5_16_16_UNORM + 1, 0, 0 },
		[20] = { VFMT5_16_16_16_UNORM + 1, 0, 0 },
		[21] = { VFMT5_16_16_16_16_UNORM + 1, 0, 0 },
		[22] = { VFMT5_16_16_SNORM + 1, 0, 0 },
		[23] = { VFMT5_16_16_16_SNORM + 1, 0, 0 },
		[24] = { VFMT5_16_16_16_16_SNORM + 1, 0, 0 },
		[25] = { VFMT5_16_16_FLOAT + 1, 0, 0 },
		[26] = { VFMT5_16_16_16_FLOAT + 1, 0, 0 },
		[27] = { VFMT5_16_16_16_16_FLOAT + 1, 0, 0 },
		[28] = { VFMT5_32_FLOAT + 1, 0, 0 },
		[29] = { VFMT5_32_32_FLOAT + 1, 0, 0 },
		[30] = { VFMT5_32_32_32_FLOAT + 1, 0, 0 },
		[31] = { VFMT5_32_32_32_32_FLOAT + 1, 0, 0 },
		[32] = { VFMT5_32_SINT + 1, 1, 0 },
		[33] = { VFMT5_32_32_SINT + 1, 1, 0 },
		[34] = { VFMT5_32_32_32_SINT + 1, 1, 0 },
		[35] = { VFMT5_32_32_32_32_SINT + 1, 1, 0 },
		[36] = { VFMT5_32_UINT + 1, 1, 0 },
		[37] = { VFMT5_32_32_UINT + 1, 1, 0 },
		[38] = { VFMT5_32_32_32_UINT + 1, 1, 0 },
		[39] = { VFMT5_32_32_32_32_UINT + 1, 1, 0 },
		[40] = { VFMT5_10_10_10_2_SNORM + 1, 0, 0 },
		[41] = { VFMT5_10_10_10_2_UNORM + 1, 0, 0 },
		[42] = { VFMT5_8_8_8_8_UNORM + 1, 0, 1 },
		[45] = { VFMT5_8_UINT + 1, 1, 0 },
		[46] = { VFMT5_8_SINT + 1, 1, 0 },
		[47] = { VFMT5_8_UNORM + 1, 0, 0 },
		[48] = { VFMT5_8_SNORM + 1, 0, 0 },
		[49] = { VFMT5_16_UINT + 1, 1, 0 },
		[50] = { VFMT5_16_SINT + 1, 1, 0 },
		[51] = { VFMT5_16_UNORM + 1, 0, 0 },
		[52] = { VFMT5_16_SNORM + 1, 0, 0 },
		[53] = { VFMT5_16_FLOAT + 1, 0, 0 },
	};
	if (mtl >= 54 || !f[mtl].fmt) {
		return 0;
	}
	a->vfmt = f[mtl].fmt - 1u;
	a->isint = f[mtl].isint;
	a->swap = f[mtl].swap ? WXYZ : WZYX;
	return 1;
}

/* MTLPixelFormat to a5xx's format, component order and bytes a pixel (Mesa fd5_format.c: the order is all swizzle) */
static const struct texfmt { uint8_t mtl, tfmt, swiz[4], cpp, srgb; } texfmts[] = {
#define SW(a, b, c, d) { A5XX_TEX_##a, A5XX_TEX_##b, A5XX_TEX_##c, A5XX_TEX_##d }
	{ 1, TFMT5_8_UNORM, SW(ZERO, ZERO, ZERO, X), 1, 0 },            /* A8Unorm */
	{ 10, TFMT5_8_UNORM, SW(X, ZERO, ZERO, ONE), 1, 0 },            /* R8Unorm */
	{ 23, TFMT5_16_UINT, SW(X, ZERO, ZERO, ONE), 2, 0 },            /* R16Uint */
	{ 40, TFMT5_5_6_5_UNORM, SW(Z, Y, X, ONE), 2, 0 },              /* B5G6R5Unorm */
	{ 43, TFMT5_5_5_5_1_UNORM, SW(Z, Y, X, W), 2, 0 },              /* BGR5A1Unorm */
	{ 105, TFMT5_32_32_FLOAT, SW(X, Y, ZERO, ONE), 8, 0 },          /* RG32Float */
	{ 25, TFMT5_16_FLOAT, SW(X, ZERO, ZERO, ONE), 2, 0 },           /* R16Float */
	{ 30, TFMT5_8_8_UNORM, SW(X, Y, ZERO, ONE), 2, 0 },             /* RG8Unorm */
	{ 55, TFMT5_32_FLOAT, SW(X, ZERO, ZERO, ONE), 4, 0 },           /* R32Float */
	{ 65, TFMT5_16_16_FLOAT, SW(X, Y, ZERO, ONE), 4, 0 },           /* RG16Float */
	{ 70, TFMT5_8_8_8_8_UNORM, SW(X, Y, Z, W), 4, 0 },              /* RGBA8Unorm */
	{ 71, TFMT5_8_8_8_8_UNORM, SW(X, Y, Z, W), 4, 1 },              /* RGBA8Unorm_sRGB */
	{ 80, TFMT5_8_8_8_8_UNORM, SW(Z, Y, X, W), 4, 0 },              /* BGRA8Unorm */
	{ 81, TFMT5_8_8_8_8_UNORM, SW(Z, Y, X, W), 4, 1 },              /* BGRA8Unorm_sRGB */
	{ 90, TFMT5_10_10_10_2_UNORM, SW(X, Y, Z, W), 4, 0 },           /* RGB10A2Unorm */
	{ 94, TFMT5_10_10_10_2_UNORM, SW(Z, Y, X, W), 4, 0 },           /* BGR10A2Unorm */
	{ 115, TFMT5_16_16_16_16_FLOAT, SW(X, Y, Z, W), 8, 0 },         /* RGBA16Float */
	{ 125, TFMT5_32_32_32_32_FLOAT, SW(X, Y, Z, W), 16, 0 },        /* RGBA32Float: Maps' route lines */
	{ 20, TFMT5_16_UNORM, SW(X, ZERO, ZERO, ONE), 2, 0 },           /* R16Unorm */
	{ 60, TFMT5_16_16_UNORM, SW(X, Y, ZERO, ONE), 4, 0 },           /* RG16Unorm */
	{ 92, TFMT5_11_11_10_FLOAT, SW(X, Y, Z, ONE), 4, 0 },           /* RG11B10Float */
	{ 12, TFMT5_8_SNORM, SW(X, ZERO, ZERO, ONE), 1, 0 },		/* R8Snorm */
	{ 13, TFMT5_8_UINT, SW(X, ZERO, ZERO, ONE), 1, 0 },		/* R8Uint */
	{ 14, TFMT5_8_SINT, SW(X, ZERO, ZERO, ONE), 1, 0 },		/* R8Sint */
	{ 22, TFMT5_16_SNORM, SW(X, ZERO, ZERO, ONE), 2, 0 },		/* R16Snorm */
	{ 24, TFMT5_16_SINT, SW(X, ZERO, ZERO, ONE), 2, 0 },		/* R16Sint: CMCapture */
	{ 32, TFMT5_8_8_SNORM, SW(X, Y, ZERO, ONE), 2, 0 },		/* RG8Snorm */
	{ 33, TFMT5_8_8_UINT, SW(X, Y, ZERO, ONE), 2, 0 },		/* RG8Uint */
	{ 34, TFMT5_8_8_SINT, SW(X, Y, ZERO, ONE), 2, 0 },		/* RG8Sint */
	{ 53, TFMT5_32_UINT, SW(X, ZERO, ZERO, ONE), 4, 0 },		/* R32Uint */
	{ 54, TFMT5_32_SINT, SW(X, ZERO, ZERO, ONE), 4, 0 },		/* R32Sint */
	{ 62, TFMT5_16_16_SNORM, SW(X, Y, ZERO, ONE), 4, 0 },		/* RG16Snorm */
	{ 63, TFMT5_16_16_UINT, SW(X, Y, ZERO, ONE), 4, 0 },		/* RG16Uint */
	{ 64, TFMT5_16_16_SINT, SW(X, Y, ZERO, ONE), 4, 0 },		/* RG16Sint */
	{ 72, TFMT5_8_8_8_8_SNORM, SW(X, Y, Z, W), 4, 0 },		/* RGBA8Snorm */
	{ 73, TFMT5_8_8_8_8_UINT, SW(X, Y, Z, W), 4, 0 },		/* RGBA8Uint */
	{ 74, TFMT5_8_8_8_8_SINT, SW(X, Y, Z, W), 4, 0 },		/* RGBA8Sint */
	{ 103, TFMT5_32_32_UINT, SW(X, Y, ZERO, ONE), 8, 0 },		/* RG32Uint */
	{ 104, TFMT5_32_32_SINT, SW(X, Y, ZERO, ONE), 8, 0 },		/* RG32Sint */
	{ 110, TFMT5_16_16_16_16_UNORM, SW(X, Y, Z, W), 8, 0 },		/* RGBA16Unorm */
	{ 112, TFMT5_16_16_16_16_SNORM, SW(X, Y, Z, W), 8, 0 },		/* RGBA16Snorm */
	{ 113, TFMT5_16_16_16_16_UINT, SW(X, Y, Z, W), 8, 0 },		/* RGBA16Uint */
	{ 114, TFMT5_16_16_16_16_SINT, SW(X, Y, Z, W), 8, 0 },		/* RGBA16Sint */
	{ 123, TFMT5_32_32_32_32_UINT, SW(X, Y, Z, W), 16, 0 },		/* RGBA32Uint */
	{ 124, TFMT5_32_32_32_32_SINT, SW(X, Y, Z, W), 16, 0 },		/* RGBA32Sint */
	{ 250, TFMT5_16_UNORM, SW(X, ZERO, ZERO, ONE), 2, 0 },          /* Depth16Unorm */
	{ 252, TFMT5_32_FLOAT, SW(X, ZERO, ZERO, ONE), 4, 0 },          /* Depth32Float */
	{ 4, TFMT5_32_FLOAT, SW(X, ZERO, ZERO, ONE), 4, 0 },            /* 260 & 255, Depth32Float_Stencil8: the depth plane (texfmt_of) */
	/* compressed (0 bytes a pixel: see swc_block_format): pairs of ASTC_wxh_sRGB, ASTC_wxh_LDR */
#define ASTC(n, t) { 186 + (n), t, SW(X, Y, Z, W), 0, 1 }, { 204 + (n), t, SW(X, Y, Z, W), 0, 0 }
	ASTC(0, TFMT5_ASTC_4x4), ASTC(1, TFMT5_ASTC_5x4), ASTC(2, TFMT5_ASTC_5x5), ASTC(3, TFMT5_ASTC_6x5), ASTC(4, TFMT5_ASTC_6x6),
	ASTC(6, TFMT5_ASTC_8x5), ASTC(7, TFMT5_ASTC_8x6), ASTC(8, TFMT5_ASTC_8x8), ASTC(9, TFMT5_ASTC_10x5), ASTC(10, TFMT5_ASTC_10x6),
	ASTC(11, TFMT5_ASTC_10x8), ASTC(12, TFMT5_ASTC_10x10), ASTC(13, TFMT5_ASTC_12x10), ASTC(14, TFMT5_ASTC_12x12),
#undef ASTC
#undef SW
};

static const struct texfmt *
texfmt_of(uint32_t mtl)
{
	if (mtl >= 256) {
		if (mtl != 260) {
			return NULL;
		}
		mtl = 4;                /* no such MTLPixelFormat: the table's bytes */
	} else if (mtl == 4) {
		return NULL;
	}
	for (unsigned i = 0; i < sizeof(texfmts) / sizeof(texfmts[0]); i++) {
		if (texfmts[i].mtl == mtl) {
			return &texfmts[i];
		}
	}
	return NULL;
}

uint32_t
swc_texture_format(uint32_t mtl)
{
	const struct texfmt *f = texfmt_of(mtl);
	return f ? f->cpp : 0;
}

uint32_t
swc_block_format(uint32_t mtl, uint32_t *w, uint32_t *h)
{
	static const uint8_t sides[15][2] = { { 4, 4 }, { 5, 4 }, { 5, 5 }, { 6, 5 }, { 6, 6 }, { 0, 0 }, { 8, 5 }, { 8, 6 }, { 8, 8 },
		{ 10, 5 }, { 10, 6 }, { 10, 8 }, { 10, 10 }, { 12, 10 }, { 12, 12 } };
	const uint32_t n = mtl >= 204 ? mtl - 204 : mtl - 186;
	if (mtl < 186 || n >= 15 || !sides[n][0]) {
		return 0;
	}
	*w = sides[n][0];
	*h = sides[n][1];
	return 16;
}

/* Mesa fd5_texture.c fd5_sampler_state_create (MIT) */
int
swc_sampler_state(const struct swc_sampler_desc *d, struct swc_sampler *s)
{
	/* ClampToEdge, MirrorClampToEdge, Repeat, MirrorRepeat, ClampToZero, ClampToBorderColor */
	static const uint8_t clamp[6] = { A5XX_TEX_CLAMP_TO_EDGE, A5XX_TEX_MIRROR_CLAMP, A5XX_TEX_REPEAT, A5XX_TEX_MIRROR_REPEAT,
		A5XX_TEX_CLAMP_TO_BORDER, A5XX_TEX_CLAMP_TO_BORDER };
	if (d->min_filter > 1 || d->mag_filter > 1 || d->mip_filter > 2 || d->compare > 7) {
		return 0;
	}
	for (int i = 0; i < 3; i++) {
		if (d->address[i] > 5 || (d->address[i] == 5 && d->border != 0)) {
			return 0;
		}
	}
	unsigned aniso = util_last_bit(MIN2(d->anisotropy >> 1, 8));
	unsigned mag = d->mag_filter ? (aniso ? A5XX_TEX_ANISO : A5XX_TEX_LINEAR) : A5XX_TEX_NEAREST;
	unsigned min = d->min_filter ? (aniso ? A5XX_TEX_ANISO : A5XX_TEX_LINEAR) : A5XX_TEX_NEAREST;
	s->samp0 = COND(d->mip_filter == 2, A5XX_TEX_SAMP_0_MIPFILTER_LINEAR_NEAR) | A5XX_TEX_SAMP_0_XY_MAG(mag) |
	    A5XX_TEX_SAMP_0_XY_MIN(min) | A5XX_TEX_SAMP_0_ANISO(aniso) | A5XX_TEX_SAMP_0_WRAP_S(clamp[d->address[0]]) |
	    A5XX_TEX_SAMP_0_WRAP_T(clamp[d->address[1]]) | A5XX_TEX_SAMP_0_WRAP_R(clamp[d->address[2]]);
	/* no levels: a LOD clamp just above 0, so that the hardware still tells min from mag */
	float lo = d->lod_min > 0 ? MIN2(d->lod_min, 14.0f) : 0, hi = d->lod_max > 0 ? MIN2(d->lod_max, 14.0f) : 0;
	s->samp1 = COND(d->pixel_coord, A5XX_TEX_SAMP_1_UNNORM_COORDS) |
	    A5XX_TEX_SAMP_1_MIN_LOD(d->mip_filter ? lo : 0) | A5XX_TEX_SAMP_1_MAX_LOD(d->mip_filter ? MAX2(hi, 0.125f) : 0.125f) |
	    A5XX_TEX_SAMP_1_COMPARE_FUNC(d->compare);
	s->bound = 1;
	return 1;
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
	return v->type == MESA_SHADER_COMPUTE ? SB4_CS_SHADER : v->type == MESA_SHADER_VERTEX ? SB4_VS_SHADER : SB4_FS_SHADER;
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

/* returns the size of a vertex's varyings in the VPC */
static uint32_t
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
	/* points: as large as [[point_size]] says, one pixel without it */
	OUT_PKT4(ring, REG_A5XX_GRAS_SU_POINT_MINMAX, 2);
	OUT_RING(ring, A5XX_GRAS_SU_POINT_MINMAX_MIN(1.0f) | A5XX_GRAS_SU_POINT_MINMAX_MAX(s[VS].v->writes_psize ? 4092.0f : 1.0f));
	OUT_RING(ring, A5XX_GRAS_SU_POINT_SIZE(1.0f));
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
		if (s[FS].v->inputs[j].slot == VARYING_SLOT_PNTC) {     /* x: 1 = S, y: 2 = T, from the upper left as Metal's */
			uint32_t loc = inloc;
			if (compmask & 1) {
				set_interp_mode(vpsrepl, loc++, 1);
			}
			if (compmask & 2) {
				set_interp_mode(vpsrepl, loc, 2);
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
	return l.max_loc;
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
		OUT_RING(ring, a->instanced && a->rate ? a->rate : 1);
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
    const struct swc_draw *dr, char *err, size_t errlen)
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
	if (dr && v->need_driver_params && ir3_const_can_upload(&cs->allocs, IR3_CONST_ALLOC_DRIVER_PARAMS, v->constlen)) {
		/* [[vertex_id]], [[instance_id]], [[base_vertex]], [[base_instance]] (Mesa ir3_emit_driver_params) */
		uint32_t offset = cs->allocs.consts[IR3_CONST_ALLOC_DRIVER_PARAMS].offset_vec4;
		uint32_t p[sizeof(struct ir3_driver_params_vs) / 4];
		struct ir3_driver_params_vs dp = {
			.vtxid_base = (uint32_t)dr->base_vertex, .instid_base = dr->base_instance, .is_indexed_draw = dr->indexed ? ~0u : 0,
		};
		memcpy(p, &dp, sizeof(p));
		const_user(ring, v, offset * 4, MIN2(MIN2((uint32_t)ARRAY_SIZE(p), align(cs->num_driver_params, 4)), (v->constlen - offset) * 4) & ~3u, p);
	}
	return 0;
}

/* a texture's descriptor (Mesa fd5_texture.c, MIT) */
static int
tex_desc(struct ring *ring, const struct swc_texture *t, unsigned dim, int array)
{
	const struct texfmt *f = texfmt_of(t->format);
	int cube = dim == GLSL_SAMPLER_DIM_CUBE, vol = dim == GLSL_SAMPLER_DIM_3D || cube || array;
	if (!t->gpu || !f || (t->pitch & 31) || (t->gpu & 31) || (vol && (t->layer == 0 || (t->layer & 4095))) || (cube && t->depth != 6)) {
		return -1;
	}
	OUT_RING(ring, A5XX_TEX_CONST_0_FMT(f->tfmt) | COND(f->srgb, A5XX_TEX_CONST_0_SRGB) |
	    A5XX_TEX_CONST_0_TILE_MODE(t->format >= 250 ? TILE5_3 : TILE5_LINEAR)     /* depth is always in tiles (boot 406) */ |
	    A5XX_TEX_CONST_0_MIPLVLS(t->levels > 1 ? t->levels - 1 : 0) | A5XX_TEX_CONST_0_SWIZ_X(f->swiz[0]) |
	    A5XX_TEX_CONST_0_SWIZ_Y(f->swiz[1]) | A5XX_TEX_CONST_0_SWIZ_Z(f->swiz[2]) | A5XX_TEX_CONST_0_SWIZ_W(f->swiz[3]));
	OUT_RING(ring, A5XX_TEX_CONST_1_WIDTH(t->width) | A5XX_TEX_CONST_1_HEIGHT(t->height));
	OUT_RING(ring, A5XX_TEX_CONST_2_PITCH(t->pitch) |
	    A5XX_TEX_CONST_2_TYPE(cube ? A5XX_TEX_CUBE : dim == GLSL_SAMPLER_DIM_3D ? A5XX_TEX_3D : dim == GLSL_SAMPLER_DIM_1D ? A5XX_TEX_1D : A5XX_TEX_2D));
	OUT_RING(ring, (vol && !cube && !array ? A5XX_TEX_CONST_3_MIN_LAYERSZ(t->layer) : 0) |
	    (vol ? A5XX_TEX_CONST_3_ARRAY_PITCH(t->layer) : 0));
	OUT_RING(ring, (uint32_t)t->gpu);
	OUT_RING(ring, (uint32_t)(t->gpu >> 32) | A5XX_TEX_CONST_5_DEPTH(cube ? t->depth / 6 : vol ? t->depth : 1));
	for (int k = 6; k < 12; k++) {
		OUT_RING(ring, 0);
	}
	return 0;
}

/*
 * One stage's samplers and textures (Mesa fd5_emit.c emit_textures, fd5_texture.c, MIT). Slots below the highest
 * used one that the shader does not read are zeros, as Mesa's dummies.
 */
static int
stage_textures(struct ring *ring, const struct swc_shader *s, const struct swc_bindings *b, uint64_t zeros, char *err, size_t errlen)
{
	uint32_t sb = s->stage == 0 ? SB4_VS_TEX : s->stage == 1 ? SB4_FS_TEX : SB4_CS_TEX;
	unsigned nt = util_last_bit(s->texs), ns = util_last_bit(s->samps);
	if (ns) {
		OUT_PKT7(ring, CP_LOAD_STATE4, 3 + 4 * ns);
		OUT_RING(ring, CP_LOAD_STATE4_0_DST_OFF(0) | CP_LOAD_STATE4_0_STATE_SRC(SS4_DIRECT) |
		    CP_LOAD_STATE4_0_STATE_BLOCK(sb) | CP_LOAD_STATE4_0_NUM_UNIT(ns));
		OUT_RING(ring, CP_LOAD_STATE4_1_STATE_TYPE(ST4_SHADER) | CP_LOAD_STATE4_1_EXT_SRC_ADDR(0));
		OUT_RING(ring, CP_LOAD_STATE4_2_EXT_SRC_ADDR_HI(0));
		for (unsigned i = 0; i < ns; i++) {
			static const struct swc_sampler none;
			const struct swc_sampler *p = !(s->samps >> i & 1) ? &none : s->inlines >> i & 1 ? &s->inline_samp[i] : &b->samp[i];
			if (p != &none && !p->bound) {
				snprintf(err, errlen, "stage %d uses sampler %u, none bound", s->stage, i);
				return -1;
			}
			OUT_RING(ring, p->samp0);
			OUT_RING(ring, p->samp1);
			OUT_RING(ring, 0);              /* every border colour is entry 0: transparent black */
			OUT_RING(ring, 0);
		}
	}
	if (nt) {
		OUT_PKT7(ring, CP_LOAD_STATE4, 3 + 12 * nt);
		OUT_RING(ring, CP_LOAD_STATE4_0_DST_OFF(0) | CP_LOAD_STATE4_0_STATE_SRC(SS4_DIRECT) |
		    CP_LOAD_STATE4_0_STATE_BLOCK(sb) | CP_LOAD_STATE4_0_NUM_UNIT(nt));
		OUT_RING(ring, CP_LOAD_STATE4_1_STATE_TYPE(ST4_CONSTANTS) | CP_LOAD_STATE4_1_EXT_SRC_ADDR(0));
		OUT_RING(ring, CP_LOAD_STATE4_2_EXT_SRC_ADDR_HI(0));
		for (unsigned i = 0; i < nt; i++) {
			const struct swc_texture null = { zeros, 1, 1, 64, 70, 1, 4096 };
			const struct swc_texture *t = (int)i == s->null_tex ? &null : &b->tex[i];
			if (!(s->texs >> i & 1)) {
				for (int k = 0; k < 12; k++) {
					OUT_RING(ring, 0);
				}
				continue;
			}
			if (tex_desc(ring, t, s->dim[i], s->arrays >> i & 1)) {
				snprintf(err, errlen, "stage %d reads texture %u: %s", s->stage, i,
				    t->gpu ? "its format or layout is not served" : "none bound");
				return -1;
			}
		}
	}
	OUT_PKT4(ring, s->stage == 0 ? REG_A5XX_TPL1_VS_TEX_COUNT : s->stage == 1 ? REG_A5XX_TPL1_FS_TEX_COUNT : REG_A5XX_TPL1_CS_TEX_COUNT, 1);
	OUT_RING(ring, s->imgs ? ~0u : nt);
	return 0;
}

uint32_t
swc_emit_draw(const struct swc_shader *vs, const struct swc_shader *fs, uint64_t vs_code, uint64_t fs_code,
    const struct swc_vattr *attrs, unsigned nattrs, const struct swc_draw *dr, const struct swc_bindings *vb, const struct swc_bindings *fb,
    uint64_t zeros, uint32_t *out, uint32_t cap, char *err, size_t errlen)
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
	if (!dr->warm) {
		/* what an earlier pass rendered may be sampled in this one: no stale lines in the UCHE (Mesa fd5_cache_flush) */
		OUT_PKT4(&r, REG_A5XX_UCHE_CACHE_INVALIDATE_MIN_LO, 5);
		OUT_RING(&r, 0);
		OUT_RING(&r, 0);
		OUT_RING(&r, 0);
		OUT_RING(&r, 0);
		OUT_RING(&r, 0x12);
		OUT_PKT7(&r, CP_WAIT_FOR_IDLE, 0);
	}
	if (vs->samps | fs->samps) {
		OUT_PKT4(&r, REG_A5XX_TPL1_TP_BORDER_COLOR_BASE_ADDR_LO, 2);
		out_addr(&r, zeros, 0);
	}
	uint32_t stride = program_emit(&r, s);
	OUT_PKT4(&r, REG_A5XX_PC_PRIMITIVE_CNTL, 1);
	OUT_RING(&r, A5XX_PC_PRIMITIVE_CNTL_STRIDE_IN_VPC(stride) | COND(dr->indexed, A5XX_PC_PRIMITIVE_CNTL_PRIMITIVE_RESTART));     /* always on in Metal */
	OUT_PKT4(&r, REG_A5XX_VFD_INDEX_OFFSET, 2);
	OUT_RING(&r, (uint32_t)dr->base_vertex);
	OUT_RING(&r, dr->base_instance);                /* VFD_INSTANCE_START_OFFSET */
	if (vertex_bufs(&r, vs->v, attrs, nattrs, err, errlen) ||
	    stage_consts(&r, vs->v, vs_code, vb->buf, SWC_BUFS, dr, err, errlen) ||
	    stage_consts(&r, fs->v, fs_code, fb->buf, SWC_BUFS, NULL, err, errlen) ||
	    stage_textures(&r, vs, vb, zeros, err, errlen) ||
	    stage_textures(&r, fs, fb, zeros, err, errlen)) {
		return 0;
	}
	if (r.over) {
		snprintf(err, errlen, "draw state needs %u dwords, room for %u", r.n, cap);
		return 0;
	}
	return r.n;
}

/* ---- kernels (Mesa fd5_compute.c, fd5_emit.c emit_ssbos, fd5_image.c, MIT; the phone's own lessons: sg_dispatch) ---- */

int
swc_runtime(const struct swc_shader *s, const struct swc_dispatch *d, const struct swc_bindings *b, uint32_t w[SWC_RT_WORDS])
{
	_Static_assert(SWC_RT_WORDS == RT_WORDS, "runtime words");
	if (s->rt < 0) {
		return 0;
	}
	memset(w, 0, 4 * RT_WORDS);
	uint32_t at = s->tg_base;
	for (uint32_t i = 0; i < s->tg_args && i < 8; i++) {
		if (i) {
			w[i - 1] = at;
		}
		at += (d->tg_length[i] + 15) & ~15u;
	}
	for (uint32_t i = 0; i < s->naddr; i++) {
		uint64_t a = s->addr[i] < SWC_BUFS ? b->buf[s->addr[i]].gpu : 0;
		w[8 + 2 * i] = (uint32_t)a;
		w[9 + 2 * i] = (uint32_t)(a >> 32);
	}
	for (uint32_t i = 0; i < SWC_TEXS; i++) {
		const struct texfmt *f = s->imgs >> i & 1 ? texfmt_of(b->tex[i].format) : NULL;
		if (f && f->swiz[0] == A5XX_TEX_Z) {
			w[RT_BGR] |= 1u << i;
		}
	}
	return 1;
}

uint32_t
swc_shader_images(const struct swc_shader *s)
{
	return s->imgs;
}

uint32_t
swc_shader_buffers(const struct swc_shader *s)
{
	return s->ssbos;
}

uint32_t
swc_shader_threadgroup(const struct swc_shader *s)
{
	return s->tg_static;
}

uint32_t
swc_emit_compute(const struct swc_shader *s, uint64_t code, const struct swc_dispatch *d, const struct swc_bindings *b, uint64_t runtime,
    uint64_t zeros, uint32_t *out, uint32_t cap, char *err, size_t errlen)
{
	const uint32_t *l = d->local, *g = d->groups;
	uint64_t threads = (uint64_t)l[0] * l[1] * l[2];
	if (!s || s->stage != 2) {
		snprintf(err, errlen, "needs a kernel function");
		return 0;
	}
	if (threads == 0 || threads > SWC_GROUP_THREADS || !g[0] || !g[1] || !g[2] || g[0] > 0xffff || g[1] > 0xffff || g[2] > 0xffff) {
		snprintf(err, errlen, "%u x %u x %u groups of %u x %u x %u: not served", g[0], g[1], g[2], l[0], l[1], l[2]);
		return 0;
	}
	uint32_t shared = MAX2(s->tg_static, s->tg_base);
	for (uint32_t i = 0; i < s->tg_args && i < 8; i++) {
		shared += (d->tg_length[i] + 15) & ~15u;
	}
	if (shared > SWC_GROUP_BYTES) {
		snprintf(err, errlen, "%u bytes of threadgroup memory: not served", shared);
		return 0;
	}
	const struct ir3_shader_variant *v = s->v;
	struct ring r = { out, 0, cap, 0 }, *ring = &r;
	unsigned instrlen = v->instrlen > 32 ? 0 : v->instrlen;
	uint32_t wgid = regid(63, 0), lid = regid(63, 0);
	for (unsigned i = 0; i < v->inputs_count; i++) {
		if (v->inputs[i].sysval && v->inputs[i].slot == SYSTEM_VALUE_WORKGROUP_ID) {
			wgid = v->inputs[i].regid;
		} else if (v->inputs[i].sysval && v->inputs[i].slot == SYSTEM_VALUE_LOCAL_INVOCATION_ID) {
			lid = v->inputs[i].regid;
		}
	}
	OUT_PKT4(ring, REG_A5XX_UCHE_CACHE_INVALIDATE_MIN_LO, 5);
	OUT_RING(ring, 0);
	OUT_RING(ring, 0);
	OUT_RING(ring, 0);
	OUT_RING(ring, 0);
	OUT_RING(ring, 0x12);
	OUT_PKT7(ring, CP_WAIT_FOR_IDLE, 0);
	OUT_PKT4(ring, REG_A5XX_SP_SP_CNTL, 1);
	OUT_RING(ring, 0);
	OUT_PKT4(ring, REG_A5XX_HLSQ_CONTROL_0_REG, 1);
	OUT_RING(ring, A5XX_HLSQ_CONTROL_0_REG_FSTHREADSIZE(TWO_QUADS) | A5XX_HLSQ_CONTROL_0_REG_CSTHREADSIZE(TWO_QUADS) | 0x880);
	OUT_PKT4(ring, REG_A5XX_SP_CS_CTRL_REG0, 1);
	OUT_RING(ring, A5XX_SP_CS_CTRL_REG0_THREADSIZE(TWO_QUADS) | A5XX_SP_CS_CTRL_REG0_HALFREGFOOTPRINT(v->info.max_half_reg + 1) |
	    A5XX_SP_CS_CTRL_REG0_FULLREGFOOTPRINT(v->info.max_reg + 1) | A5XX_SP_CS_CTRL_REG0_BRANCHSTACK(ir3_shader_branchstack_hw(v)) |
	    COND(instrlen != 0, A5XX_SP_CS_CTRL_REG0_BUFFER) | 0x2);
	OUT_PKT4(ring, REG_A5XX_HLSQ_CS_CONFIG, 1);
	OUT_RING(ring, A5XX_HLSQ_CS_CONFIG_ENABLED);
	OUT_PKT4(ring, REG_A5XX_HLSQ_CS_CNTL, 1);
	OUT_RING(ring, A5XX_HLSQ_CS_CNTL_INSTRLEN(instrlen) | COND(s->ssbos || s->imgs, A5XX_HLSQ_CS_CNTL_SSBO_ENABLE));
	OUT_PKT4(ring, REG_A5XX_SP_CS_CONFIG, 1);
	OUT_RING(ring, A5XX_SP_CS_CONFIG_ENABLED);
	OUT_PKT4(ring, REG_A5XX_HLSQ_CS_CONSTLEN, 2);
	OUT_RING(ring, align(v->constlen, 4));          /* in vec4, not in fours as Mesa has it (boot 242) */
	OUT_RING(ring, instrlen);
	OUT_PKT4(ring, REG_A5XX_SP_CS_OBJ_START_LO, 6);
	out_addr(ring, code, 0);
	OUT_RING(ring, 0);
	OUT_RING(ring, 0);
	OUT_RING(ring, 0);
	OUT_RING(ring, 0);
	OUT_PKT4(ring, REG_A5XX_HLSQ_UPDATE_CNTL, 1);
	OUT_RING(ring, 0x1f00000);
	OUT_PKT4(ring, REG_A5XX_HLSQ_CS_CNTL_0, 2);
	OUT_RING(ring, A5XX_HLSQ_CS_CNTL_0_WGIDCONSTID(wgid) | A5XX_HLSQ_CS_CNTL_0_UNK0(regid(63, 0)) | A5XX_HLSQ_CS_CNTL_0_UNK1(regid(63, 0)) |
	    A5XX_HLSQ_CS_CNTL_0_LOCALIDREGID(lid));
	OUT_RING(ring, 0);                              /* threads in linear order (boot 242) */
	if (instrlen) {
		const struct stage st = { .v = v, .i = &v->info, .code = code };
		emit_shader(ring, &st);
	}

	struct swc_buf bufs[SWC_BUFS + 2];
	memset(bufs, 0, sizeof(bufs));
	memcpy(bufs, b->buf, sizeof(b->buf));
	if (s->rt >= 0) {
		bufs[s->rt] = (struct swc_buf) { runtime, 4 * RT_WORDS };
	}
	if (stage_consts(ring, v, code, bufs, SWC_BUFS + 2, NULL, err, errlen)) {
		return 0;
	}
	const struct ir3_const_state *cs = ir3_const_state(v);
	if (v->need_driver_params && ir3_const_can_upload(&cs->allocs, IR3_CONST_ALLOC_DRIVER_PARAMS, v->constlen)) {
		uint32_t offset = cs->allocs.consts[IR3_CONST_ALLOC_DRIVER_PARAMS].offset_vec4;
		const struct ir3_driver_params_cs dp = {
			.num_work_groups_x = g[0], .num_work_groups_y = g[1], .num_work_groups_z = g[2], .work_dim = 3, .subgroup_size = 32,
			.local_group_size_x = l[0], .local_group_size_y = l[1], .local_group_size_z = l[2], .subgroup_id_shift = 5,
		};
		uint32_t p[sizeof(dp) / 4];
		memcpy(p, &dp, sizeof(p));
		const_user(ring, v, offset * 4, MIN2(MIN2((uint32_t)ARRAY_SIZE(p), align(cs->num_driver_params, 4)), (v->constlen - offset) * 4) & ~3u, p);
	}
	if (cs->image_dims.count && ir3_const_can_upload(&cs->allocs, IR3_CONST_ALLOC_IMAGE_DIMS, v->constlen)) {
		/* the shader works out a pixel's byte offset itself: bytes a pixel, a row, a slice (Mesa ir3_emit_image_dims) */
		uint32_t offset = cs->allocs.consts[IR3_CONST_ALLOC_IMAGE_DIMS].offset_vec4, p[4 * SWC_TEXS] = { 0 };
		for (unsigned i = 0; i < SWC_TEXS; i++) {
			if (cs->image_dims.mask >> i & 1) {
				const struct swc_texture *t = &b->tex[i];
				uint32_t *q = &p[cs->image_dims.off[i]];
				q[0] = swc_texture_format(t->format);
				q[1] = t->pitch;
				q[2] = t->layer ? t->layer : t->pitch * t->height;
			}
		}
		const_user(ring, v, offset * 4, MIN2(align(cs->image_dims.count, 4), (v->constlen - offset) * 4), p);
	}

	if (s->samps) {
		OUT_PKT4(ring, REG_A5XX_TPL1_TP_BORDER_COLOR_BASE_ADDR_LO, 2);
		out_addr(ring, zeros, 0);
	}
	if (stage_textures(ring, s, b, zeros, err, errlen)) {
		return 0;
	}
	unsigned n = s->ssbos;
	for (int k = 0; k < 2 && n; k++) {
		OUT_PKT7(ring, CP_LOAD_STATE4, 3 + 2 * n);
		OUT_RING(ring, CP_LOAD_STATE4_0_DST_OFF(0) | CP_LOAD_STATE4_0_STATE_SRC(SS4_DIRECT) | CP_LOAD_STATE4_0_STATE_BLOCK(SB4_CS_SSBO) |
		    CP_LOAD_STATE4_0_NUM_UNIT(n));
		OUT_RING(ring, CP_LOAD_STATE4_1_STATE_TYPE(k ? ST4_UBO : ST4_CONSTANTS));
		OUT_RING(ring, 0);
		for (unsigned i = 0; i < n; i++) {
			if (k) {
				out_addr(ring, bufs[i].gpu, 0);
			} else {
				OUT_RING(ring, A5XX_SSBO_1_0_WIDTH(bufs[i].size & 0xffff));
				OUT_RING(ring, A5XX_SSBO_1_1_HEIGHT(bufs[i].size >> 16));
			}
		}
	}
	for (unsigned i = 0; i < SWC_TEXS; i++) {
		if (!(s->imgs >> i & 1)) {
			continue;
		}
		const struct swc_texture *t = &b->tex[i];
		const struct texfmt *f = texfmt_of(t->format);
		if (!t->gpu || !f || !f->cpp || f->srgb || t->format >= 250) {
			snprintf(err, errlen, "writes texture %u: %s", i, t->gpu ? "its format is not served" : "none bound");
			return 0;
		}
		int vol = s->idim[i] == GLSL_SAMPLER_DIM_3D || (s->iarrays >> i & 1);
		if (v->image_mapping.image_to_tex[i] != IBO_INVALID) {
			OUT_PKT7(ring, CP_LOAD_STATE4, 3 + 12);
			OUT_RING(ring, CP_LOAD_STATE4_0_DST_OFF(v->image_mapping.image_to_tex[i] + v->image_mapping.tex_base) |
			    CP_LOAD_STATE4_0_STATE_SRC(SS4_DIRECT) | CP_LOAD_STATE4_0_STATE_BLOCK(SB4_CS_TEX) | CP_LOAD_STATE4_0_NUM_UNIT(1));
			OUT_RING(ring, CP_LOAD_STATE4_1_STATE_TYPE(ST4_CONSTANTS));
			OUT_RING(ring, 0);
			if (tex_desc(ring, t, s->idim[i], s->iarrays >> i & 1)) {
				snprintf(err, errlen, "reads and writes texture %u: its layout is not served", i);
				return 0;
			}
		}
		OUT_PKT7(ring, CP_LOAD_STATE4, 3 + 2);
		OUT_RING(ring, CP_LOAD_STATE4_0_DST_OFF(n + i) | CP_LOAD_STATE4_0_STATE_SRC(SS4_DIRECT) | CP_LOAD_STATE4_0_STATE_BLOCK(SB4_CS_SSBO) |
		    CP_LOAD_STATE4_0_NUM_UNIT(1));
		OUT_RING(ring, CP_LOAD_STATE4_1_STATE_TYPE(ST4_CONSTANTS));
		OUT_RING(ring, 0);
		OUT_RING(ring, A5XX_SSBO_1_0_FMT(f->tfmt) | A5XX_SSBO_1_0_WIDTH(t->width));
		OUT_RING(ring, A5XX_SSBO_1_1_HEIGHT(t->height) | A5XX_SSBO_1_1_DEPTH(vol ? t->depth : 1));
		OUT_PKT7(ring, CP_LOAD_STATE4, 3 + 2);
		OUT_RING(ring, CP_LOAD_STATE4_0_DST_OFF(n + i) | CP_LOAD_STATE4_0_STATE_SRC(SS4_DIRECT) | CP_LOAD_STATE4_0_STATE_BLOCK(SB4_CS_SSBO) |
		    CP_LOAD_STATE4_0_NUM_UNIT(1));
		OUT_RING(ring, CP_LOAD_STATE4_1_STATE_TYPE(ST4_UBO));
		OUT_RING(ring, 0);
		out_addr(ring, t->gpu, 0);
	}

	OUT_PKT4(ring, REG_A5XX_HLSQ_CS_NDRANGE_0, 7);
	OUT_RING(ring, A5XX_HLSQ_CS_NDRANGE_0_KERNELDIM(3) | A5XX_HLSQ_CS_NDRANGE_0_LOCALSIZEX(l[0] - 1) |
	    A5XX_HLSQ_CS_NDRANGE_0_LOCALSIZEY(l[1] - 1) | A5XX_HLSQ_CS_NDRANGE_0_LOCALSIZEZ(l[2] - 1));
	for (int i = 0; i < 3; i++) {
		OUT_RING(ring, l[i] * g[i]);
		OUT_RING(ring, 0);
	}
	OUT_PKT4(ring, REG_A5XX_HLSQ_CS_KERNEL_GROUP_X, 3);
	OUT_RING(ring, 1);
	OUT_RING(ring, 1);
	OUT_RING(ring, 1);
	OUT_PKT7(ring, CP_EXEC_CS, 4);
	OUT_RING(ring, 0);
	OUT_RING(ring, g[0]);
	OUT_RING(ring, g[1]);
	OUT_RING(ring, g[2]);
	OUT_PKT7(ring, CP_WAIT_FOR_IDLE, 0);
	if (r.over) {
		snprintf(err, errlen, "dispatch needs %u dwords, room for %u", r.n, cap);
		return 0;
	}
	return r.n;
}
