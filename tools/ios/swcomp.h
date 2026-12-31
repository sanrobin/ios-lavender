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
	uint64_t bits;                  /* the value's bytes from bit 0 up, as memcpy leaves them (bool: 0/1) */
	uint64_t more[3];               /* bytes 8..31 of a value wider than 8 (float3, float4) */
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

/* ---- compiled shaders kept for drawing (swc_shader) and their draw state ---- */
#ifdef __cplusplus
extern "C" {
#endif
/* a function's type in a library: 0 vertex, 1 fragment, 2 kernel, 3 unqualified (a bare module); -1 none */
int swc_library_function_type(const void *lib, size_t size, const char *name);
/* the function constants a function declares: how many (up to max written), 0 for none or no such function */
struct swc_constant_decl {
	char name[64], type[16];        /* "fc_generic", "bool" */
	uint32_t index;
	int required;                   /* 0: declared optional (the shader asks is_function_constant_defined) */
};
int swc_function_constants(const void *lib, size_t size, const char *entry, struct swc_constant_decl *d, int max);
struct swc_shader;
/* where compiled shaders are kept (a string that stays); the default is the window server's */
void swc_cache_dir(const char *dir);
struct swc_shader *swc_shader_new(const void *lib, size_t size, const char *entry, const struct swc_constant *fc,
    unsigned nfc, unsigned gpu_id, char *err, size_t errlen);
void swc_shader_free(struct swc_shader *s);
int swc_shader_stage(const struct swc_shader *s);                       /* 0 vertex, 1 fragment, 2 compute */
const uint32_t *swc_shader_code(const struct swc_shader *s, uint32_t *ndwords);  /* code + its constant data */
uint32_t swc_shader_info(const struct swc_shader *s, char *t, size_t n);      /* one line for a log */

struct swc_vattr {                      /* a vertex attribute as the Metal vertex descriptor gives it */
	uint32_t attr;                  /* [[attribute(n)]] */
	uint32_t vfmt, swap, isint;     /* a5xx_vtx_fmt, a3xx_color_swap, integer */
	uint64_t gpu;                   /* address of the first vertex's attribute */
	uint32_t size, stride;          /* bytes from there to the buffer's end; the layout's stride */
	uint32_t instanced;             /* steps per instance, not per vertex */
	uint32_t rate;                  /* instances per step (0: 1) */
};
/* which vertices: base_vertex is vertexStart for a draw without indices, baseVertex with them */
struct swc_draw {
	int32_t base_vertex;
	uint32_t base_instance, indexed;
	uint32_t warm;                  /* 1: a later draw of the same pass that does not read the target: nothing new to see in memory */
};
struct swc_buf {                        /* a Metal buffer binding: [[buffer(n)]] */
	uint64_t gpu;                   /* 0: nothing bound */
	uint32_t size;
};
struct swc_texture {                    /* a Metal texture binding: [[texture(n)]]; linear */
	uint64_t gpu;                   /* 0: nothing bound */
	uint32_t width, height, pitch;  /* pitch: bytes a row, a multiple of 64 */
	uint32_t format;                /* MTLPixelFormat */
	uint32_t depth, layer;          /* 3D, array, cube (6): slices, and bytes a slice (a multiple of 4096); else 0 */
	uint32_t levels;                /* 0 or 1: one; more: each after the one before, rows of max(1, w >> n) pixels rounded up to 64 bytes */
};
struct swc_sampler {                    /* a Metal sampler binding: [[sampler(n)]], swc_sampler_state's words */
	uint32_t samp0, samp1;
	uint32_t bound;
};
struct swc_sampler_desc {               /* MTLSamplerDescriptor's values */
	uint32_t min_filter, mag_filter, mip_filter;    /* 0 nearest, 1 linear; mip 0 none, 1 nearest, 2 linear */
	uint32_t address[3];            /* MTLSamplerAddressMode: s, t, r */
	uint32_t anisotropy;            /* 1..16 */
	uint32_t pixel_coord;           /* !normalizedCoordinates */
	uint32_t compare;               /* MTLCompareFunction */
	uint32_t border;                /* MTLSamplerBorderColor: only 0, transparent black, is served */
	float lod_min, lod_max;
};
enum { SWC_BUFS = 31, SWC_TEXS = 16, SWC_SAMPS = 16 };
struct swc_bindings {                   /* what one stage has bound */
	struct swc_buf buf[SWC_BUFS];
	struct swc_texture tex[SWC_TEXS];
	struct swc_sampler samp[SWC_SAMPS];
};
/* bytes a pixel of a MTLPixelFormat the shaders can sample; 0 if not served */
uint32_t swc_texture_format(uint32_t mtl);
/* 16 if MTL is a compressed format (ASTC, not HDR), with the pixels a block of 16 bytes covers; else 0 */
uint32_t swc_block_format(uint32_t mtl, uint32_t *w, uint32_t *h);
/* 0 if the descriptor asks for something not served */
int swc_sampler_state(const struct swc_sampler_desc *d, struct swc_sampler *s);
/* the texture slot to bind the render target to: the shader reads it ([[color(0)]]); -1 if not */
int swc_shader_fetch(const struct swc_shader *s);
/* for the depth registers' PLANE_CNTL: 1 the shader decides about the pixel (discard, depth), 2 and it reads its position */
uint32_t swc_shader_depth(const struct swc_shader *s);
/* the texture and sampler slots the optimised shader reads, a bit each */
void swc_shader_slots(const struct swc_shader *s, uint32_t *texs, uint32_t *samps);
/* MTLVertexFormat to vfmt/swap/isint; 0 if not served */
int swc_vertex_format(uint32_t mtl, struct swc_vattr *a);
/*
 * The draw's shader state as PM4 (Mesa fd5_program_emit, fd5_emit_vertex_bufs,
 * ir3_emit_user_consts / ubos / immediates, emit_textures, MIT): the program,
 * the vertex fetch, the draw's vertex and instance bases (registers and driver
 * parameters), both stages' constants, textures and samplers.
 * vs_code/fs_code: where swc_shader_code is in GPU memory. zeros: 4 KB of
 * zeroed GPU memory (the border colours, and Metal's null texture). Returns
 * the dwords written to out, 0 on error (err says why).
 */
uint32_t swc_emit_draw(const struct swc_shader *vs, const struct swc_shader *fs, uint64_t vs_code, uint64_t fs_code,
    const struct swc_vattr *attrs, unsigned nattrs, const struct swc_draw *dr, const struct swc_bindings *vb, const struct swc_bindings *fb,
    uint64_t zeros, uint32_t *out, uint32_t cap, char *err, size_t errlen);

/* a kernel's dispatch: groups, threads a group, the lengths of the [[threadgroup(n)]] arguments */
struct swc_dispatch {
	uint32_t groups[3], local[3];
	uint32_t tg_length[8];
};
enum { SWC_GROUP_THREADS = 512, SWC_GROUP_BYTES = 32768, SWC_RT_WORDS = 32 };
/* 1: the kernel wants a constant buffer with these words at `runtime' (what only the dispatch knows); 0: none */
int swc_runtime(const struct swc_shader *s, const struct swc_dispatch *d, const struct swc_bindings *b, uint32_t w[SWC_RT_WORDS]);
uint32_t swc_shader_images(const struct swc_shader *s);                 /* the texture slots it writes, a bit each */
uint32_t swc_shader_buffers(const struct swc_shader *s);                /* how many buffer slots it may write */
uint32_t swc_shader_threadgroup(const struct swc_shader *s);            /* bytes of threadgroup memory it declares itself */
/* the whole dispatch as PM4: program, constants, textures, buffers, images, the start and the wait; 0 on error */
uint32_t swc_emit_compute(const struct swc_shader *s, uint64_t code, const struct swc_dispatch *d, const struct swc_bindings *b, uint64_t runtime,
    uint64_t zeros, uint32_t *out, uint32_t cap, char *err, size_t errlen);
#ifdef __cplusplus
}
#endif
#endif
