/*
 * swcomp: one Metal function (AIR, from a .metallib or bare bitcode) to
 * Adreno 5xx machine code, on the phone. AIR -> NIR by hakios's front end
 * (MIT), NIR -> ir3 by Mesa (MIT); see tools/ios/mk-air-ios.sh.
 */
#ifndef SWCOMP_H
#define SWCOMP_H
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct swc_constant {                   /* a function constant as the pipeline supplies it */
	uint32_t index;
	uint64_t bits;                  /* the value's bits, as AIR reads them (bool: 0/1) */
};

struct swc_result {
	int stage;                      /* 0 vertex, 1 fragment, 2 compute (gl_shader_stage: 0, 4, 5 mapped) */
	uint32_t *words;                /* the machine code, malloc'd (swc_free) */
	uint32_t ndwords;
	uint32_t instrlen;              /* in units of 16 instructions (SP_*_CTRL_REG0 / instrlen as Mesa) */
	uint32_t instrs, nops;
	int max_reg, max_half_reg;      /* full and half register footprint - 1 (-1: none) */
	uint32_t constlen;              /* vec4s of constants the shader reads */
	uint32_t num_resources, num_varyings, num_render_targets;
	uint64_t usec;                  /* the compile's time */
	char err[200];
};

/* The library's function count and the name of function i (NULL past the end) */
int swc_library_functions(const void *lib, size_t size);
const char *swc_library_function_name(const void *lib, size_t size, int i);

/* Compile ENTRY of LIB (a .metallib, or LLVM bitcode when it is not one) for gpu_id (512). 0 on success. */
int swc_compile(const void *lib, size_t size, const char *entry, const struct swc_constant *fc, unsigned nfc,
    unsigned gpu_id, struct swc_result *r);
void swc_free(struct swc_result *r);

#ifdef __cplusplus
}
#endif
#endif
