/*
 * sgpu: the userland core of the lavender GPU (Adreno 512, a5xx) on top of
 * the kernel's HakiosGPU service (iokit/Kernel/arm/SweetGPU.cpp, patch 0269).
 * It is the layer a Metal plug-in sits on: a device, buffers, compute
 * kernels and command buffers that are filled, committed and waited for.
 * Shaped after hakios-metal's gpu/command/compute layers (MIT,
 * github.com/oosexgang/hakios-metal), which are a6xx; the a5xx state here
 * is what tools/ios/gputest.c proved on the phone (boots 239-242), with the
 * registers from Mesa's fd5_compute.c (MIT).
 *
 * Built freestanding against the libSystem/IOKit stubs (tools/ios, the .tbd files).
 */
#ifndef SGPU_H
#define SGPU_H
#include <stdint.h>
#include <stddef.h>

typedef unsigned int mach_port_t;
typedef mach_port_t io_object_t, io_service_t, io_connect_t;

struct sg_device {
	io_connect_t conn;
	uint64_t chip;                  /* GET_PARAM CHIP_ID */
};

/* GPU memory: physically contiguous, mapped into the program. GPU addresses
 * are physical (the GPU MMU is in pass-through), so only root may open. */
struct sg_buffer {
	uint32_t handle;
	uint64_t gpu, size;
	volatile uint32_t *cpu;
};

/* A compute kernel: ir3 words for the a5xx (whole units of 16 instructions)
 * in a buffer of its own: a shader address is never reused for another
 * program (boot 242: the GPU ran a stale one from UCHE). The workgroup id
 * comes in r48.xyz, the local id in r0.xyz. */
struct sg_kernel {
	struct sg_buffer code;
	uint32_t units;                 /* 16-instruction units */
	uint32_t fullregs;              /* highest full register used + 1 */
};

#define SG_MAX_BOS 1024         /* HG_SUBMIT_BOS (kernel 0299; 256 before) */

struct sg_submit_bo { uint32_t flags, handle; uint64_t presumed; };

struct sg_tex {
	const struct sg_buffer *buf;
	uint64_t offset;
	uint32_t width, height, pitch, bgra;
	uint32_t linear;                /* 1: bilinear, else nearest; clamped to the edge */
	uint32_t fmt, srgb;             /* as sg_target's; fmt 0: 32-bit RGBA8/BGRA8 (bgra) */
};
/* viewport (Metal: origin top left, y down in the target), scissor, colour write mask and blend colour of a draw */
struct sg_raster {
	float x, y, w, h, znear, zfar;
	uint32_t sx, sy, sw, sh;        /* within the target, not empty */
	uint32_t mask;                  /* 1 red, 2 green, 4 blue, 8 alpha */
	float blend[4];
	uint32_t su;                    /* GRAS_SU_CNTL's cull front 1, cull back 2, front is clockwise 4, depth bias 0x800 */
	float bias, slope, clamp;       /* the depth bias */
};
/* a depth and stencil buffer and its test for the next sg_draw (Mesa fd5_gmem.c emit_zs, fd5_zsa.c, MIT) */
struct sg_zs {
	const struct sg_buffer *buf;
	uint64_t zoff, soff;
	uint32_t zfmt;                  /* a5xx_depth_format: 0 none, 1 16-bit, 4 32-bit float */
	uint32_t zpitch, spitch;        /* bytes a row; spitch 0: no stencil */
	uint32_t rows;
	uint32_t depth, stencil;        /* RB_DEPTH_CNTL, RB_STENCIL_CONTROL */
	uint32_t ref, ref_bf;           /* RB_STENCILREFMASK: reference, read mask << 8, write mask << 16; front, back */
	uint32_t plane;                 /* RB_DEPTH_PLANE_CNTL (swc_shader_depth) */
	uint32_t how;                   /* SG_UNCHANGED or 0 */
};
struct sg_cmdbuf {
	struct sg_device *dev;
	struct sg_buffer stream;        /* PM4; the last 64 bytes hold the end marker */
	uint32_t n, cap;
	uint32_t nbos;
	struct sg_submit_bo *bos;       /* SG_MAX_BOS of them, from sg_cmdbuf_new */
	uint32_t fence;
	uint32_t dispatches;
	uint32_t draws;
	int err;                        /* while filling; commit refuses. SG_ERR_* below */
	struct sg_tex tex;               /* sg_texture: for SG_TEXTURE draws */
	const struct sg_buffer *border;  /* zeroed: TPL1 border colours */
	uint32_t blend;                  /* RB_MRT_BLEND_CONTROL[0] for the next draws, 0: no blending (sg_blend_control) */
	const uint32_t *ext;             /* compiled shaders' draw state (swcomp swc_emit_draw) for the next sg_draw: */
	uint32_t next;                   /* replaces the built-in programs and constants; cleared by sg_draw */
	const struct sg_raster *ras;     /* for the next sg_draw (0: the whole target, all channels); cleared by it */
	const struct sg_zs *zs;          /* for the next sg_draw (0: no depth or stencil); cleared by it */
	int zused;                       /* a draw had one: the depth cache is flushed with the colour cache */
	uint32_t su;                     /* GRAS_SU_CNTL's bits as the last draw of the pass left them */
	int warm;                        /* with ext: the draw before was one of the same pass, with ext: only what differs is written */
	uint32_t instances;              /* with ext: 0 is 1 */
	uint64_t idx;                    /* with ext: the first index's address (0: no indices), */
	uint32_t idxmax, idx32;          /* how many the buffer holds from there, and 32-bit instead of 16-bit ones */
	uint64_t bad[8];                 /* the first impossible draw since sg_commit: the target's width, height, pitch, offset, its buffer's size; count, stride, ext */
};

/*
 * SG_UNCHANGED: the CPU has not written it since the last commit, so the
 * kernel (0290) need not clean the cache, and sg_wait does not fetch what the
 * GPU wrote: sg_buffer_read does, before the CPU looks. SG_FIRST: only the
 * first bytes were written (sg_use_first).
 */
enum { SG_READ = 1, SG_WRITE = 2, SG_UNCHANGED = 0x10000000, SG_FIRST = 0x20000000 };

/* sg_cmdbuf.err: a draw or copy with impossible values, not in the stream (the rest is good); the stream is full; too many buffers */
enum { SG_ERR_ARGS = 1, SG_ERR_FULL = 2, SG_ERR_BUFFERS = 3 };

int  sg_open(struct sg_device *d);
void sg_close(struct sg_device *d);
void sg_log(struct sg_device *d, const char *text);    /* stdout and the kernel log */
uint64_t sg_now_ns(void);

int  sg_buffer_new(struct sg_device *d, struct sg_buffer *b, uint64_t size);
/* an IOSurface's memory as a buffer (kernel 0280, request 0x7e; contiguous surfaces only). b NULL: describe only */
struct sg_surface { uint64_t size; uint32_t offset, rowBytes, width, height, pixelFormat, planes; };
int  sg_surface_buffer(struct sg_device *d, uint32_t surfaceID, struct sg_buffer *b, struct sg_surface *info);
/* the same without a CPU mapping (b->cpu 0): a screen surface is 11 MB, a daemon's jetsam limit 6 MB */
int  sg_surface_gpu(struct sg_device *d, uint32_t surfaceID, struct sg_buffer *b, struct sg_surface *info);
/* map a buffer that has none (sg_surface_gpu) */
int  sg_buffer_map(struct sg_device *d, struct sg_buffer *b);
void sg_buffer_free(struct sg_device *d, struct sg_buffer *b);

int  sg_kernel_new(struct sg_device *d, struct sg_kernel *k, const uint32_t *words, uint32_t units, uint32_t fullregs);
void sg_kernel_free(struct sg_device *d, struct sg_kernel *k);

int  sg_cmdbuf_new(struct sg_device *d, struct sg_cmdbuf *cb, uint32_t bytes);
void sg_cmdbuf_free(struct sg_cmdbuf *cb);
void sg_cmdbuf_reset(struct sg_cmdbuf *cb);
void sg_use(struct sg_cmdbuf *cb, const struct sg_buffer *b, uint32_t how);
void sg_use_first(struct sg_cmdbuf *cb, const struct sg_buffer *b, uint64_t n);
int  sg_buffer_read(struct sg_device *d, struct sg_buffer *b);
/* consts: nvec4 vec4s loaded at c0; grid in workgroups, local size in invocations */
void sg_dispatch(struct sg_cmdbuf *cb, const struct sg_kernel *k, const uint32_t *consts, uint32_t nvec4,
    const uint32_t groups[3], const uint32_t local[3]);
/* a dispatch as ready words (swcomp swc_emit_compute); the buffers it uses are the caller's to name (sg_use) */
void sg_dispatch_words(struct sg_cmdbuf *cb, const uint32_t *w, uint32_t n);
void sg_barrier(struct sg_cmdbuf *cb);                  /* wait for idle, then a fresh UCHE */

/*
 * Drawing (boot 221 proved the pipeline, gputest drew the first triangle
 * from userland on boot 224): bypass mode (no GMEM tiles), straight into
 * linear memory, RGBA8 in 32-bit pixels. The vertex shader gets one
 * RGBA32F attribute per vertex in r0 and writes the position from r0; the
 * fragment shader writes the colour from r0 and may read nvec4 constants
 * from c0 (no varyings yet). Viewport: x right, y down from (-1,-1) at the
 * top left (not Metal's y up yet).
 */
struct sg_target {
	const struct sg_buffer *buf;
	uint64_t offset;
	uint32_t width, height, pitch;  /* pitch in bytes, a multiple of 64 */
	uint32_t bgra;                  /* 1: B,G,R,A in memory (iOS surfaces), 0: R,G,B,A */
	uint32_t yup;                   /* 1: y up (Metal: +1 is the top row), else y down */
	uint32_t how;                   /* SG_UNCHANGED or 0 */
	uint32_t fmt, cpp, srgb;        /* sg_target_format's; fmt 0: 32-bit RGBA8/BGRA8 (bgra) */
};
enum { SG_LINES = 2, SG_LINESTRIP = 3, SG_TRIANGLES = 4, SG_TRISTRIP = 6, SG_POINTS = 9 };     /* DI_PT_TRILIST, DI_PT_TRISTRIP */
/*
 * or'ed into prim: SG_VCOLOR, a second vertex attribute (RGBA32F at 16)
 * goes to the FS as a varying at locations 0-3 (a5xx_draw_state_vc; the
 * FS reads it with bary.f, fs_vcolor.asm; the VS needs 2 registers).
 */
enum { SG_VCOLOR = 0x100 };
/*
 * SG_TEXTURE (with SG_VCOLOR's layout: the second attribute is the
 * texture coordinate u, v, -, -): the FS samples texture 0 (fs_tex.asm),
 * set by sg_texture for the draws after it.
 */
enum { SG_TEXTURE = 0x200 };
/* an MTLPixelFormat as a render target: fills fmt, cpp, srgb, bgra; 0 if not served */
int sg_target_format(uint32_t mtl, struct sg_target *t);
void sg_texture(struct sg_cmdbuf *cb, const struct sg_tex *t);
void sg_rendered(struct sg_cmdbuf *cb);                 /* what was drawn so far is in memory and can be sampled */
/* Metal MTLBlendFactor / MTLBlendOperation values to cb->blend; 0 if unsupported */
uint32_t sg_blend_control(uint32_t srgb, uint32_t drgb, uint32_t oprgb, uint32_t sa, uint32_t da, uint32_t opa);
void sg_draw(struct sg_cmdbuf *cb, const struct sg_target *t, const struct sg_kernel *vs, const struct sg_kernel *fs,
    const uint32_t *fsconsts, uint32_t nvec4, const struct sg_buffer *vb, uint64_t vboffset, uint32_t stride,
    uint32_t first, uint32_t count, uint32_t prim);
/*
 * h rows of w bytes from one buffer to another with the 2D unit; any offsets and row lengths. how: SG_UNCHANGED or 0.
 * Complete when it returns to the stream: what follows sees the copy.
 */
void sg_copy(struct sg_cmdbuf *cb, const struct sg_buffer *s, uint64_t so, uint64_t sp, uint32_t show,
    const struct sg_buffer *d, uint64_t dof, uint64_t dp, uint32_t dhow, uint64_t w, uint64_t h);
int  sg_commit(struct sg_cmdbuf *cb);
/* waits for the fence, then has the kernel hand each written buffer to the CPU */
int  sg_wait(struct sg_cmdbuf *cb, uint64_t timeout_ns);
uint32_t sg_end_marker(const struct sg_cmdbuf *cb);     /* 1 once the GPU passed the end of the last commit */

#endif
