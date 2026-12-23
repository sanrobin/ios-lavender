/*
 * swcomp: AIR to Adreno 5xx machine code on the phone (swcomp.h). The order of
 * the passes is Mesa's ir3_cmdline.c with hakios's AIR mode (both MIT).
 */
#include "swcomp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>

#include "compiler/nir/nir.h"
#include "compiler/air/nir_air.h"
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

int
swc_library_functions(const void *lib, size_t size)
{
	struct air_metallib m;
	const char *err;
	void *mem = ralloc_context(NULL);
	int n = is_metallib(lib, size) && air_metallib_parse(mem, lib, size, &m, &err) ? (int)m.num_functions : -1;
	ralloc_free(mem);
	return n;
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
