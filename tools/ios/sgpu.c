/*
 * sgpu: see sgpu.h. The request layouts are Linux msm_drm.h's, numbered as
 * hakios-metal's gpu.hpp numbers them (MIT); the PM4 header formulas are
 * Mesa's freedreno_pm4.h (MIT).
 */
#include "sgpu.h"
#include "a5xx_draw.h"
#include "a5xx_draw_vc.h"        /* generated: tools/ios/a5xx-tri-state.py --c */

typedef int kern_return_t;
typedef struct __CFDictionary *CFMutableDictionaryRef;
extern mach_port_t mach_task_self_;
extern int printf(const char *, ...);
extern uint64_t mach_continuous_time(void);
struct mach_timebase_info { uint32_t numer, denom; };
extern kern_return_t mach_timebase_info(struct mach_timebase_info *);
extern CFMutableDictionaryRef IOServiceMatching(const char *);
extern io_service_t IOServiceGetMatchingService(mach_port_t, CFMutableDictionaryRef);
extern kern_return_t IOServiceOpen(io_service_t, mach_port_t, uint32_t, io_connect_t *);
extern kern_return_t IOServiceClose(io_connect_t);
extern kern_return_t IOObjectRelease(io_object_t);
extern kern_return_t IOConnectCallStructMethod(io_connect_t, uint32_t, const void *, size_t, void *, size_t *);
extern kern_return_t IOConnectMapMemory64(io_connect_t, uint32_t, mach_port_t, uint64_t *, uint64_t *, uint32_t);
extern kern_return_t IOConnectUnmapMemory64(io_connect_t, uint32_t, mach_port_t, uint64_t);

struct MsmTimespec { int64_t seconds, nanoseconds; };
struct MsmParam { uint32_t pipe, param; uint64_t value; uint32_t len, pad; };
struct MsmGemNew { uint64_t size; uint32_t flags, handle; };
struct MsmGemInfo { uint32_t handle, info; uint64_t value; uint32_t len, pad; };
struct MsmGemCpuPrep { uint32_t handle, op; struct MsmTimespec timeout; };
struct MsmSubmitCmd { uint32_t type, submit_idx, submit_offset, size, pad, nr_relocs; uint64_t relocs; };
struct MsmGemSubmit {
	uint32_t flags, fence, nr_bos, nr_cmds;
	uint64_t bos, cmds;
	int32_t fence_fd;
	uint32_t queueid;
	uint64_t in_syncobjs, out_syncobjs;
	uint32_t nr_in_syncobjs, nr_out_syncobjs, syncobj_stride, pad;
};
struct MsmWaitFence { uint32_t fence, flags; struct MsmTimespec timeout; uint32_t queueid, pad; };
struct DrmGemClose { uint32_t handle, pad; };
struct SweetLog { char text[120]; };
struct HakiosSurface { uint32_t surface, handle; uint64_t size; uint32_t offset, rowBytes, width, height, pixelFormat, planes; };
enum {
	kGemClose = 0x09, kGetParam = 0x40, kGemNew = 0x42, kGemInfo = 0x43, kGemCpuPrep = 0x44,
	kGemSubmit = 0x46, kWaitFence = 0x47, kHakiosSurface = 0x7e, kSweetLog = 0x7f,
};
#define kIOReturnNotReady 0xe00002d8

static int
req(struct sg_device *d, uint32_t n, void *s, size_t size)
{
	size_t out = size;
	return IOConnectCallStructMethod(d->conn, n, s, size, s, &out);
}

uint64_t
sg_now_ns(void)
{
	static struct mach_timebase_info tb;
	if (tb.denom == 0) {
		mach_timebase_info(&tb);
	}
	return mach_continuous_time() * tb.numer / tb.denom;
}

static struct MsmTimespec
deadline(uint64_t timeout_ns)
{
	uint64_t t = sg_now_ns() + timeout_ns;
	struct MsmTimespec s = { (int64_t)(t / 1000000000ull), (int64_t)(t % 1000000000ull) };
	return s;
}

void
sg_log(struct sg_device *d, const char *t)
{
	struct SweetLog l;
	int i;
	for (i = 0; t[i] && i < 119; i++) {
		l.text[i] = t[i];
	}
	l.text[i] = 0;
	printf("sgpu: %s\n", l.text);
	if (d && d->conn) {
		(void)req(d, kSweetLog, &l, sizeof(l));
	}
}

int
sg_open(struct sg_device *d)
{
	d->conn = 0;
	d->chip = 0;
	io_service_t s = IOServiceGetMatchingService(0, IOServiceMatching("HakiosGPU"));
	if (s == 0) {
		return -1;
	}
	int r = IOServiceOpen(s, mach_task_self_, 0, &d->conn);
	IOObjectRelease(s);
	if (r) {
		d->conn = 0;
		return r;
	}
	struct MsmParam p = { 1, 3, 0, 0, 0 };             /* MSM_PIPE_3D0, MSM_PARAM_CHIP_ID */
	if ((r = req(d, kGetParam, &p, sizeof(p))) == 0) {
		d->chip = p.value;
	}
	return r;
}

void
sg_close(struct sg_device *d)
{
	if (d->conn) {
		IOServiceClose(d->conn);
		d->conn = 0;
	}
}

int
sg_buffer_new(struct sg_device *d, struct sg_buffer *b, uint64_t size)
{
	struct MsmGemNew n = { size, 0, 0 };
	struct MsmGemInfo i = { 0, 1, 0, 0, 0 };           /* MSM_INFO_GET_IOVA */
	uint64_t addr = 0, sz = 0;
	int r = req(d, kGemNew, &n, sizeof(n));
	b->handle = 0;
	b->cpu = 0;
	if (r) {
		return r;
	}
	i.handle = n.handle;
	if ((r = req(d, kGemInfo, &i, sizeof(i))) ||
	    (r = IOConnectMapMemory64(d->conn, n.handle, mach_task_self_, &addr, &sz, 1 /* kIOMapAnywhere */))) {
		struct DrmGemClose c = { n.handle, 0 };
		(void)req(d, kGemClose, &c, sizeof(c));
		return r;
	}
	b->handle = n.handle;
	b->gpu = i.value;
	b->size = sz;
	b->cpu = (volatile uint32_t *)(uintptr_t)addr;
	/* the kernels add 32-bit offsets to the low address word: a buffer must not cross 4 GiB */
	if ((b->gpu >> 32) != ((b->gpu + sz - 1) >> 32)) {
		sg_log(d, "buffer crosses a 4 GiB line: shader address sums would wrap");
	}
	return 0;
}

static int surface(struct sg_device *d, uint32_t id, struct sg_buffer *b, struct sg_surface *info, int map);

int
sg_surface_buffer(struct sg_device *d, uint32_t id, struct sg_buffer *b, struct sg_surface *info)
{
	return surface(d, id, b, info, 1);
}

int
sg_surface_gpu(struct sg_device *d, uint32_t id, struct sg_buffer *b, struct sg_surface *info)
{
	return surface(d, id, b, info, 0);
}

int
sg_buffer_map(struct sg_device *d, struct sg_buffer *b)
{
	uint64_t addr = 0, sz = 0;
	if (b->cpu) {
		return 0;
	}
	int r = IOConnectMapMemory64(d->conn, b->handle, mach_task_self_, &addr, &sz, 1 /* kIOMapAnywhere */);
	if (r == 0) {
		b->size = sz;
		b->cpu = (volatile uint32_t *)(uintptr_t)addr;
	}
	return r;
}

static int
surface(struct sg_device *d, uint32_t id, struct sg_buffer *b, struct sg_surface *info, int map)
{
	struct HakiosSurface h = { id, b ? 0 : 0xffffffffu, 0, 0, 0, 0, 0, 0, 0 };
	int r = req(d, kHakiosSurface, &h, sizeof(h));
	if (info) {
		info->size = h.size;
		info->offset = h.offset;
		info->rowBytes = h.rowBytes;
		info->width = h.width;
		info->height = h.height;
		info->pixelFormat = h.pixelFormat;
		info->planes = h.planes;
	}
	if (r || b == 0) {
		return r;
	}
	struct MsmGemInfo i = { h.handle, 1, 0, 0, 0 };
	if ((r = req(d, kGemInfo, &i, sizeof(i)))) {
		return r;
	}
	b->handle = h.handle;
	b->gpu = i.value;
	b->size = h.size;
	b->cpu = 0;
	return map ? sg_buffer_map(d, b) : 0;
}

void
sg_buffer_free(struct sg_device *d, struct sg_buffer *b)
{
	if (b->handle == 0) {
		return;
	}
	if (b->cpu) {
		(void)IOConnectUnmapMemory64(d->conn, b->handle, mach_task_self_, (uint64_t)(uintptr_t)b->cpu);
	}
	struct DrmGemClose c = { b->handle, 0 };
	(void)req(d, kGemClose, &c, sizeof(c));
	b->handle = 0;
	b->cpu = 0;
}

int
sg_kernel_new(struct sg_device *d, struct sg_kernel *k, const uint32_t *words, uint32_t units, uint32_t fullregs)
{
	int r = sg_buffer_new(d, &k->code, units * 128);
	if (r) {
		return r;
	}
	for (uint32_t i = 0; i < units * 32; i++) {
		k->code.cpu[i] = words[i];
	}
	k->units = units;
	k->fullregs = fullregs;
	return 0;
}

void
sg_kernel_free(struct sg_device *d, struct sg_kernel *k)
{
	sg_buffer_free(d, &k->code);
}

/* --- PM4 --- */
static uint32_t
parity(uint32_t v)
{
	return (0x9669 >> (0xf & (v ^ (v >> 4) ^ (v >> 8) ^ (v >> 12) ^ (v >> 16) ^ (v >> 20) ^ (v >> 24) ^ (v >> 28)))) & 1;
}

static int
room(struct sg_cmdbuf *cb, uint32_t words)
{
	if (cb->n + words > cb->cap) {
		cb->err = SG_ERR_FULL;
		return 0;
	}
	return 1;
}
static void put(struct sg_cmdbuf *cb, uint32_t v) { if (cb->n < cb->cap) cb->stream.cpu[cb->n++] = v; }
static void
pkt4(struct sg_cmdbuf *cb, uint32_t reg, uint32_t cnt)
{
	put(cb, 0x40000000u | cnt | (parity(cnt) << 7) | ((reg & 0x3ffff) << 8) | (parity(reg) << 27));
}
static void
pkt7(struct sg_cmdbuf *cb, uint32_t op, uint32_t cnt)
{
	put(cb, 0x70000000u | cnt | (parity(cnt) << 15) | ((op & 0x7f) << 16) | (parity(op) << 23));
}
static void reg1(struct sg_cmdbuf *cb, uint32_t reg, uint32_t v) { pkt4(cb, reg, 1); put(cb, v); }
static void put64(struct sg_cmdbuf *cb, uint64_t a) { put(cb, (uint32_t)a); put(cb, (uint32_t)(a >> 32)); }

enum {
	CP_WAIT_FOR_IDLE = 0x26, CP_LOAD_STATE4 = 0x30, CP_EXEC_CS = 0x33, CP_EVENT_WRITE = 0x46,
	CACHE_FLUSH_TS = 4, CACHE_INVALIDATE = 31,
	SB4_CS_SHADER = 13, ST4_SHADER = 0, ST4_CONSTANTS = 1, SS4_DIRECT = 0, SS4_INDIRECT = 2,
};
#define END_AT (cb->cap)                /* the end marker word, just past the stream */

int
sg_cmdbuf_new(struct sg_device *d, struct sg_cmdbuf *cb, uint32_t bytes)
{
	cb->dev = d;
	int r = sg_buffer_new(d, &cb->stream, bytes);
	if (r) {
		return r;
	}
	cb->cap = (uint32_t)(cb->stream.size / 4) - 16;
	sg_cmdbuf_reset(cb);
	return 0;
}

void
sg_cmdbuf_free(struct sg_cmdbuf *cb)
{
	sg_buffer_free(cb->dev, &cb->stream);
}

void
sg_cmdbuf_reset(struct sg_cmdbuf *cb)
{
	cb->n = 0;
	cb->nbos = 0;
	cb->fence = 0;
	cb->dispatches = 0;
	cb->draws = 0;
	cb->err = 0;
	cb->zs = 0;
	cb->zused = 0;
	cb->su = 0;
	sg_use(cb, &cb->stream, SG_READ | SG_WRITE);
	pkt7(cb, CP_EVENT_WRITE, 1); put(cb, CACHE_INVALIDATE);
	pkt7(cb, CP_WAIT_FOR_IDLE, 0);
}

void
sg_use(struct sg_cmdbuf *cb, const struct sg_buffer *b, uint32_t how)
{
	for (uint32_t i = 0; i < cb->nbos; i++) {
		if (cb->bos[i].handle == b->handle) {
			/* unchanged only if every use says so */
			uint32_t f = cb->bos[i].flags;
			cb->bos[i].flags = ((f | how) & 3) | (f & how & SG_UNCHANGED);
			return;
		}
	}
	if (cb->nbos == SG_MAX_BOS) {
		cb->err = SG_ERR_BUFFERS;
		return;
	}
	cb->bos[cb->nbos].flags = how;
	cb->bos[cb->nbos].handle = b->handle;
	cb->bos[cb->nbos].presumed = 0;
	cb->nbos++;
}

/* at commit: of a buffer in use, only the first n bytes were written */
void
sg_use_first(struct sg_cmdbuf *cb, const struct sg_buffer *b, uint64_t n)
{
	for (uint32_t i = 0; i < cb->nbos; i++) {
		if (cb->bos[i].handle == b->handle) {
			cb->bos[i].flags |= SG_FIRST;
			cb->bos[i].presumed = n;
		}
	}
}

/* what the GPU wrote, for the CPU to read */
int
sg_buffer_read(struct sg_device *d, struct sg_buffer *b)
{
	struct MsmGemCpuPrep p = { b->handle, 1, deadline(2000000000ull) };
	return req(d, kGemCpuPrep, &p, sizeof(p));
}

void
sg_barrier(struct sg_cmdbuf *cb)
{
	if (!room(cb, 3)) {
		return;
	}
	pkt7(cb, CP_WAIT_FOR_IDLE, 0);
	pkt7(cb, CP_EVENT_WRITE, 1); put(cb, CACHE_INVALIDATE);
}

/*
 * One dispatch, register by register as gputest's cs_variant proved them
 * (fd5_compute.c order). What the phone taught:
 *   - HLSQ_CS_CONSTLEN counts vec4s: 1 gave the shader c0 alone (boot 242);
 *   - HLSQ_CS_CNTL_1 0 = linear order (1 is tiled: only local id 0 of each
 *     wave ran right in groups after the first);
 *   - the workgroup id must go to the shared register r48 (WGIDCONSTID
 *     0xc0); a normal register got it in lane 0 alone.
 */
void
sg_dispatch(struct sg_cmdbuf *cb, const struct sg_kernel *k, const uint32_t *consts, uint32_t nvec4,
    const uint32_t groups[3], const uint32_t local[3])
{
	uint32_t constlen = (nvec4 + 3) & ~3u;
	if (constlen == 0) {
		constlen = 4;
	}
	if (!room(cb, 64 + nvec4 * 4) || local[0] * local[1] * local[2] == 0 || local[0] * local[1] * local[2] > 1024 ||
	    groups[0] * groups[1] * groups[2] == 0 || k->fullregs == 0 || k->fullregs > 48) {
		cb->err = 1;
		return;
	}
	sg_use(cb, &k->code, SG_READ);
	uint32_t dim = local[2] > 1 || groups[2] > 1 ? 3 : local[1] > 1 || groups[1] > 1 ? 2 : 1;
	uint64_t sh = k->code.gpu;
	reg1(cb, 0xe580, 0);                            /* SP_SP_CNTL */
	reg1(cb, 0xe784, 0x880);                        /* HLSQ_CONTROL_0: CS TWO_QUADS */
	reg1(cb, 0xe5f0, (k->fullregs << 10) | (3u << 25) | 6u);       /* SP_CS_CTRL_REG0: full regs, branchstack 3, threadsize/varying */
	reg1(cb, 0xe790, 1);                            /* HLSQ_CS_CONFIG: enabled */
	reg1(cb, 0xe796, k->units << 1);                /* HLSQ_CS_CNTL: INSTRLEN */
	reg1(cb, 0xe589, 1);                            /* SP_CS_CONFIG: enabled */
	pkt4(cb, 0xe7dc, 2); put(cb, constlen); put(cb, k->units);     /* HLSQ_CS_CONSTLEN, HLSQ_CS_INSTRLEN */
	pkt4(cb, 0xe5f3, 2); put64(cb, sh);             /* SP_CS_OBJ_START */
	reg1(cb, 0xe78a, 0x1f00000);                    /* HLSQ_UPDATE_CNTL */
	pkt4(cb, 0xe7b7, 2);                            /* HLSQ_CS_CNTL_0/1 */
	put(cb, 0xc0u | (0xfcu << 8) | (0xfcu << 16) | (0u << 24));     /* WGIDCONSTID r48.x, KERNELDIM/LOCALID: none/none, LOCALIDREGID r0.x */
	put(cb, 0);                                     /* WORKITEMRASTORDER_LINEAR */
	pkt7(cb, CP_LOAD_STATE4, 3);                    /* the program, from its buffer */
	put(cb, (SS4_INDIRECT << 16) | (SB4_CS_SHADER << 18) | (k->units << 22));
	put(cb, ((uint32_t)sh & ~3u) | ST4_SHADER); put(cb, (uint32_t)(sh >> 32));
	if (nvec4) {
		pkt7(cb, CP_LOAD_STATE4, 3 + nvec4 * 4);  /* the constants, inline at c0 */
		put(cb, (SS4_DIRECT << 16) | (SB4_CS_SHADER << 18) | (nvec4 << 22));
		put(cb, ST4_CONSTANTS); put(cb, 0);
		for (uint32_t i = 0; i < nvec4 * 4; i++) {
			put(cb, consts[i]);
		}
	}
	reg1(cb, 0xe751, 0);                            /* TPL1_CS_TEX_COUNT */
	pkt4(cb, 0xe7b0, 7);                            /* HLSQ_CS_NDRANGE_0..6 */
	put(cb, dim | ((local[0] - 1) << 2) | ((local[1] - 1) << 12) | ((local[2] - 1) << 22));
	put(cb, local[0] * groups[0]); put(cb, 0);
	put(cb, local[1] * groups[1]); put(cb, 0);
	put(cb, local[2] * groups[2]); put(cb, 0);
	pkt4(cb, 0xe7b9, 3); put(cb, 1); put(cb, 1); put(cb, 1);       /* HLSQ_CS_KERNEL_GROUP_X/Y/Z */
	pkt7(cb, CP_EXEC_CS, 4); put(cb, 0); put(cb, groups[0]); put(cb, groups[1]); put(cb, groups[2]);
	pkt7(cb, CP_WAIT_FOR_IDLE, 0);
	cb->dispatches++;
}

/* PC_CCU_FLUSH_COLOR_TS: what the colour cache holds, out to memory (the timestamp to the stream's end area) */
static void
ccu_flush(struct sg_cmdbuf *cb)
{
	uint64_t ts = cb->stream.gpu + (uint64_t)(cb->cap + 4) * 4;
	pkt7(cb, CP_EVENT_WRITE, 4); put(cb, 0x1d); put64(cb, ts); put(cb, cb->draws);
	if (cb->zused) {
		pkt7(cb, CP_EVENT_WRITE, 4); put(cb, 0x1c); put64(cb, ts); put(cb, cb->draws);  /* PC_CCU_FLUSH_DEPTH_TS */
	}
	pkt7(cb, CP_WAIT_FOR_IDLE, 0);
}

void
sg_rendered(struct sg_cmdbuf *cb)
{
	if (!room(cb, 24)) {
		return;
	}
	ccu_flush(cb);
	/* UCHE_CACHE_INVALIDATE (Mesa fd5_cache_flush): with the CACHE_INVALIDATE event alone the next draw sampled the old texels (boot 408) */
	pkt4(cb, 0x0e91, 5); put64(cb, 0); put64(cb, 0); put(cb, 0x12);
	pkt7(cb, CP_WAIT_FOR_IDLE, 0);
}

/*
 * One draw: gputest's prologue (bypass rendering), the state of
 * a5xx_draw_state, both programs from their buffers, the FS constants and
 * CP_DRAW_INDX_OFFSET with auto indices.
 */
void
sg_texture(struct sg_cmdbuf *cb, const struct sg_tex *t)
{
	cb->tex = *t;
	sg_use(cb, t->buf, SG_READ);
}

/*
 * Texture 0 and sampler 0 for the FS, as Mesa fd5_emit.c emit_textures
 * (MIT): CP_LOAD_STATE4 to SB4_FS_TEX (4; boot 280 used 6, SB4_UBO, and hung), the sampler as ST4_SHADER (4
 * dwords), the texture as ST4_CONSTANTS (12); TPL1_FS_TEX_COUNT 1 and the
 * border colour base.
 */
static void
emit_texture(struct sg_cmdbuf *cb)
{
	const struct sg_tex *t = &cb->tex;
	uint64_t a = t->buf->gpu + t->offset;
	uint32_t f = t->linear ? 1 : 0;
	pkt7(cb, CP_LOAD_STATE4, 3 + 4);
	put(cb, (SS4_DIRECT << 16) | (4u << 18) | (1u << 22));
	put(cb, 0 /* ST4_SHADER */); put(cb, 0);
	put(cb, f << 1 | f << 3 | 1u << 5 | 1u << 8 | 1u << 11);        /* TEX_SAMP_0: XY_MAG/MIN, WRAP_S/T/R clamp to edge */
	put(cb, 32u << 8); put(cb, 0); put(cb, 0);                      /* TEX_SAMP_1..3: MAX_LOD 0.125 as Mesa (min or mag decided by the HW), normalised coordinates */
	pkt7(cb, CP_LOAD_STATE4, 3 + 12);
	put(cb, (SS4_DIRECT << 16) | (4u << 18) | (1u << 22));
	put(cb, ST4_CONSTANTS); put(cb, 0);
	put(cb, 0u << 4 | 1u << 7 | 2u << 10 | 3u << 13 | (t->fmt ? t->fmt : 48u) << 22 | (t->bgra ? 1u : 0u) << 30 | (t->srgb ? 4u : 0u));     /* TEX_CONST_0: XYZW, TFMT5_8_8_8_8_UNORM, swap WXYZ for BGRA */
	put(cb, t->width | t->height << 15);                            /* TEX_CONST_1 */
	put(cb, t->pitch << 7 | 1u << 29);                              /* TEX_CONST_2: pitch in bytes, A5XX_TEX_2D */
	put(cb, 0);                                                     /* TEX_CONST_3 */
	put(cb, (uint32_t)a & ~31u); put(cb, (uint32_t)(a >> 32) | 1u << 17);     /* TEX_CONST_4/5: base, depth 1 */
	for (int i = 6; i < 12; i++) {
		put(cb, 0);
	}
	reg1(cb, 0xe750, 1);                                            /* TPL1_FS_TEX_COUNT */
	if (cb->border) {
		pkt4(cb, 0xe706, 2); put(cb, (uint32_t)cb->border->gpu); put(cb, (uint32_t)(cb->border->gpu >> 32));   /* TPL1_TP_BORDER_COLOR_BASE_ADDR */
	}
}

/*
 * Metal blend factors and operations to a5xx RB_MRT_BLEND_CONTROL
 * (adreno_common.xml adreno_rb_blend_factor, a3xx_rb_blend_opcode; the
 * operations map 1:1). 0 for a factor this does not handle.
 */
static int
blend_factor(uint32_t f)
{
	/* Zero One SrcColor 1-SrcColor SrcAlpha 1-SrcAlpha DstColor 1-DstColor DstAlpha 1-DstAlpha SrcAlphaSaturated BlendColor 1-BlendColor BlendAlpha 1-BlendAlpha */
	static const uint8_t t[15] = { 0, 1, 4, 5, 6, 7, 8, 9, 10, 11, 16, 12, 13, 14, 15 };
	return f < 15 ? t[f] : -1;
}

uint32_t
sg_blend_control(uint32_t srgb, uint32_t drgb, uint32_t oprgb, uint32_t sa, uint32_t da, uint32_t opa)
{
	int a = blend_factor(srgb), b = blend_factor(drgb), c = blend_factor(sa), e = blend_factor(da);
	if (a < 0 || b < 0 || c < 0 || e < 0 || oprgb > 4 || opa > 4) {
		return 0;
	}
	uint32_t v = (uint32_t)a | oprgb << 5 | (uint32_t)b << 8 | (uint32_t)c << 16 | opa << 21 | (uint32_t)e << 24;
	return v ? v : 1u << 31;        /* all zero factors, add: still blending (bit 31 is outside every field) */
}

int
sg_target_format(uint32_t mtl, struct sg_target *t)
{
	/* a5xx_color_fmt; swap 1 (WXYZ) for the B, G, R, A orders */
	static const struct { uint8_t mtl, fmt, cpp, srgb, bgra; } f[] = {
		{ 1, 0x02, 1, 0, 0 }, { 10, 0x03, 1, 0, 0 }, { 25, 0x17, 2, 0, 0 }, { 30, 0x0f, 2, 0, 0 },     /* A8 R8 R16F RG8 */
		{ 55, 0x4a, 4, 0, 0 }, { 65, 0x45, 4, 0, 0 }, { 70, 0x30, 4, 0, 0 }, { 71, 0x30, 4, 1, 0 },    /* R32F RG16F RGBA8 sRGB */
		{ 80, 0x30, 4, 0, 1 }, { 81, 0x30, 4, 1, 1 }, { 90, 0x37, 4, 0, 0 }, { 94, 0x37, 4, 0, 1 },    /* BGRA8 sRGB RGB10A2 BGR10A2 */
		{ 40, 0x0e, 2, 0, 1 }, { 43, 0x0a, 2, 0, 1 }, /* B5G6R5 BGR5A1 */ { 115, 0x62, 8, 0, 0 },                                                                        /* RGBA16F */
	};
	for (unsigned i = 0; i < sizeof(f) / sizeof(f[0]); i++) {
		if (f[i].mtl == mtl) {
			t->fmt = f[i].fmt;
			t->cpp = f[i].cpp;
			t->srgb = f[i].srgb;
			t->bgra = f[i].bgra;
			return 1;
		}
	}
	return 0;
}

/* binary16 of a colour component (no denormals, no infinities) */
static uint32_t
half_of(float f)
{
	union { float f; uint32_t u; } x = { f };
	int e = (int)(x.u >> 23 & 255) - 127 + 15;
	uint32_t s = x.u >> 16 & 0x8000;
	return e <= 0 ? s : e > 30 ? s | 0x7bff : s | (uint32_t)e << 10 | (x.u >> 13 & 0x3ff);
}

static uint32_t fbits(float f) { union { float f; uint32_t u; } x = { f }; return x.u; }

void
sg_draw(struct sg_cmdbuf *cb, const struct sg_target *t, const struct sg_kernel *vs, const struct sg_kernel *fs,
    const uint32_t *fsconsts, uint32_t nvec4, const struct sg_buffer *vb, uint64_t vboffset, uint32_t stride,
    uint32_t first, uint32_t count, uint32_t prim)
{
	const struct sg_raster *ras = cb->ras;
	const struct sg_zs *zs = cb->zs;
	cb->ras = 0;
	cb->zs = 0;
	int full = !room(cb, 720 + nvec4 * 4 + cb->next);
	if (full || t->width == 0 || t->height == 0 || t->width > 8192 || t->height > 8192 ||
	    (t->pitch & 63) || t->pitch < t->width * (t->fmt ? t->cpp : 4) || count == 0 || stride == 0 || nvec4 > 16 ||
	    t->offset + (uint64_t)t->pitch * t->height > t->buf->size || (!cb->ext && vboffset + (uint64_t)stride * (first + count) > vb->size)) {
		if (!full && cb->err == 0) {
			cb->err = SG_ERR_ARGS;
		}
		cb->ext = 0;            /* not for the next draw */
		cb->next = 0;
		cb->idx = 0;
		cb->instances = 0;
		cb->warm = 0;
		return;
	}
	sg_use(cb, t->buf, SG_WRITE | t->how);
	sg_use(cb, &vs->code, SG_READ);
	sg_use(cb, &fs->code, SG_READ);
	sg_use(cb, vb, SG_READ);
	if (zs) {
		sg_use(cb, zs->buf, SG_READ | SG_WRITE | zs->how);
	}
	/*
	 * A later draw of the same pass: the target, the base state and the caches
	 * are as the draw before left them, and the GPU keeps the order of the
	 * pixels by itself. No flush, no idle (Mesa has none between draws either).
	 */
	const int compiled = cb->ext != 0;
	const int warm = cb->warm && compiled && cb->draws;
	cb->warm = 0;
	if (warm) {
		cb->draws++;
		goto raster;
	}
	/*
	 * The colour cache: invalidated before the first draw only. Boot 260:
	 * with the invalidate before every draw, the second draw threw away
	 * the clear's last 8192 pixels (still in the CCU, never written).
	 * Between draws it is flushed.
	 */
	if (cb->draws++ == 0) {
		pkt7(cb, CP_EVENT_WRITE, 1); put(cb, 0x19);     /* PC_CCU_INVALIDATE_COLOR */
	} else {
		ccu_flush(cb);
	}
	if (zs && !cb->zused) {
		pkt7(cb, CP_EVENT_WRITE, 1); put(cb, 0x18);     /* PC_CCU_INVALIDATE_DEPTH */
		cb->zused = 1;
	}
	cb->su = 0;
	reg1(cb, 0xe3b0, 1);                                    /* PC_POWER_CNTL */
	reg1(cb, 0xe4f0, 1);                                    /* VFD_POWER_CNTL */
	pkt7(cb, CP_WAIT_FOR_IDLE, 0);
	reg1(cb, 0x0cc7, 64u << 21);                            /* RB_CCU_CNTL: bypass */
	reg1(cb, 0xe140, 1u << 17);                             /* RB_CNTL: BYPASS */
	pkt7(cb, 0x6c, 5); put(cb, 1); put(cb, 0); put(cb, 0); put(cb, 0); put(cb, 0);     /* CP_SET_RENDER_MODE BYPASS */
	pkt7(cb, 100, 1); put(cb, 1);                           /* CP_SET_VISIBILITY_OVERRIDE */
	struct a5xx_draw p = {
		.rt = t->buf->gpu + t->offset, .vs = vs->code.gpu, .fs = fs->code.gpu, .vb = vb->gpu + vboffset + (uint64_t)stride * first,
		.width = t->width, .height = t->height, .pitch = t->pitch, .swap = t->bgra ? 1 : 0,     /* WXYZ: Mesa fd5's B8G8R8A8 */
		.vs_units = vs->units, .fs_units = fs->units, .vs_regs = vs->fullregs, .fs_regs = fs->fullregs,
		.fs_constlen = nvec4 ? nvec4 : 1, .vb_size = stride * count, .vb_stride = stride, .yup = t->yup,
	};
	p.fs_outreg = (prim & SG_TEXTURE) ? 8 : 4;                              /* fs_tex.asm: r2, fs_vcolor.asm: r1 */
	p.fs_ctrl = 0;                                                  /* boot 294: no PIXLODENABLE (Mesa sets it only for need_pixlod) */
	cb->n += (prim & (SG_VCOLOR | SG_TEXTURE)) ? a5xx_draw_state_vc(cb->stream.cpu + cb->n, &p) : a5xx_draw_state(cb->stream.cpu + cb->n, &p);
	if (prim & SG_TEXTURE) {
		emit_texture(cb);
	}
	if (t->fmt) {
		reg1(cb, 0xe152, t->fmt | (t->bgra ? 1u : 0u) << 13 | t->srgb << 15);    /* RB_MRT_BUF_INFO[0] */
		reg1(cb, 0xe5d3, t->fmt | t->srgb << 10);                                /* SP_FS_MRT_REG[0] */
	}
	if (zs) {
		/* the base state has none; a later draw of the pass has the same */
		uint64_t za = zs->zfmt ? zs->buf->gpu + zs->zoff : 0, sa = zs->spitch ? zs->buf->gpu + zs->soff : 0;
		reg1(cb, 0xe000, 0x40);                         /* GRAS_CL_CNTL: ZERO_GB_SCALE_Z, clip z at 0 as Metal */
		pkt4(cb, 0xe1b2, 5); put(cb, zs->zfmt); put64(cb, za);          /* RB_DEPTH_BUFFER_INFO, BASE, PITCH, ARRAY_PITCH */
		put(cb, (zs->zfmt ? zs->zpitch : 0) >> 6); put(cb, (zs->zfmt ? zs->zpitch * zs->rows : 0) >> 6);
		reg1(cb, 0xe098, zs->zfmt);                     /* GRAS_SU_DEPTH_BUFFER_INFO */
		reg1(cb, 0xe100, 0);                            /* GRAS_LRZ_CNTL */
		pkt4(cb, 0xe1c1, 5); put(cb, zs->spitch ? 1 : 0); put64(cb, sa);        /* RB_STENCIL_INFO: SEPARATE_STENCIL, BASE, PITCH.. */
		put(cb, zs->spitch >> 6); put(cb, zs->spitch * zs->rows >> 6);
	}
raster:;
	if (zs) {
		reg1(cb, 0xe1b1, zs->zfmt ? zs->depth : 0);     /* RB_DEPTH_CNTL */
		reg1(cb, 0xe1b0, zs->plane);                    /* RB_DEPTH_PLANE_CNTL */
		reg1(cb, 0xe094, zs->plane);                    /* GRAS_SU_DEPTH_PLANE_CNTL */
		reg1(cb, 0xe1c0, zs->spitch ? zs->stencil : 0); /* RB_STENCIL_CONTROL */
		pkt4(cb, 0xe1c6, 2); put(cb, zs->ref); put(cb, zs->ref_bf);     /* RB_STENCILREFMASK, _BF */
	}
	if ((ras ? ras->su : 0) != cb->su || (ras && (ras->su & 0x800))) {
		cb->su = ras ? ras->su : 0;
		reg1(cb, 0xe090, 0x10 | cb->su);                /* GRAS_SU_CNTL (the base state's line width) */
		if (cb->su & 0x800) {
			pkt4(cb, 0xe095, 3); put(cb, fbits(ras->slope)); put(cb, fbits(ras->bias)); put(cb, fbits(ras->clamp));
		}
	}
	uint32_t mask = ras ? ras->mask & 15 : 15;
	if (ras) {
		pkt4(cb, 0xe010, 6);                                    /* GRAS_CL_VPORT_X/Y/Z OFFSET/SCALE */
		put(cb, fbits(ras->x + ras->w / 2)); put(cb, fbits(ras->w / 2));
		put(cb, fbits(ras->y + ras->h / 2)); put(cb, fbits(t->yup ? -ras->h / 2 : ras->h / 2));
		put(cb, fbits(ras->znear)); put(cb, fbits(ras->zfar - ras->znear));
		pkt4(cb, 0xe0aa, 2);                                    /* GRAS_SC_SCREEN_SCISSOR: Metal's scissor */
		put(cb, ras->sx | ras->sy << 16); put(cb, (ras->sx + ras->sw - 1) | (ras->sy + ras->sh - 1) << 16);
		pkt4(cb, 0xe1a0, 8);                                    /* RB_BLEND_RED..ALPHA: UNORM8 and half in one word, then the float */
		for (int i = 0; i < 4; i++) {
			float v = ras->blend[i] < 0 ? 0 : ras->blend[i] > 1 ? 1 : ras->blend[i];
			put(cb, (uint32_t)(v * 255 + 0.5f) | half_of(ras->blend[i]) << 16); put(cb, fbits(ras->blend[i]));
		}
	}
	if (warm && !cb->blend) {
		pkt4(cb, 0xe150, 2); put(cb, 12u << 3 | mask << 7); put(cb, 0);   /* no blending, as the base state */
		reg1(cb, 0xe5c9, 0);
		reg1(cb, 0xe1a9, 0xffffu << 16);
	} else if (mask != 15) {
		reg1(cb, 0xe150, 12u << 3 | mask << 7);                 /* RB_MRT_CONTROL[0]: ROP_COPY, the channels written */
	}
	if (cb->blend) {
		/*
		 * Blending on render target 0, as Mesa fd5_blend.c (MIT): the draw
		 * state wrote copy / no blend; these come after it.
		 */
		pkt4(cb, 0xe150, 2);                                    /* RB_MRT_CONTROL[0], RB_MRT_BLEND_CONTROL[0] */
		put(cb, 1u | 2u | 12u << 3 | mask << 7);               /* BLEND | BLEND2 | ROP_COPY | the channels written */
		put(cb, cb->blend & 0x7fffffffu);
		reg1(cb, 0xe5c9, 1u | 0x100u);                          /* SP_BLEND_CNTL: ENABLE_BLEND mrt 0 | UNK8 */
		reg1(cb, 0xe1a9, 1u | 0xffffu << 16);                   /* RB_BLEND_CNTL: ENABLE_BLEND mrt 0, sample mask */
	}
	prim &= 0xff;
	if (cb->ext) {
		/* compiled shaders: their program, vertex fetch and constants (swc_emit_draw), after the base state */
		for (uint32_t i = 0; i < cb->next; i++) {
			put(cb, cb->ext[i]);
		}
		cb->ext = 0;
		cb->next = 0;
		goto draw;
	}
	pkt7(cb, CP_LOAD_STATE4, 3);                            /* VS program, SB4_VS_SHADER */
	put(cb, (SS4_INDIRECT << 16) | (8u << 18) | (vs->units << 22));
	put(cb, ((uint32_t)vs->code.gpu & ~3u) | ST4_SHADER); put(cb, (uint32_t)(vs->code.gpu >> 32));
	pkt7(cb, CP_LOAD_STATE4, 3);                            /* FS program, SB4_FS_SHADER */
	put(cb, (SS4_INDIRECT << 16) | (12u << 18) | (fs->units << 22));
	put(cb, ((uint32_t)fs->code.gpu & ~3u) | ST4_SHADER); put(cb, (uint32_t)(fs->code.gpu >> 32));
	if (nvec4) {
		pkt7(cb, CP_LOAD_STATE4, 3 + nvec4 * 4);         /* FS constants at c0 */
		put(cb, (SS4_DIRECT << 16) | (12u << 18) | (nvec4 << 22));
		put(cb, ST4_CONSTANTS); put(cb, 0);
		for (uint32_t i = 0; i < nvec4 * 4; i++) {
			put(cb, fsconsts[i]);
		}
	}
draw:
	/*
	 * CP_DRAW_INDX_OFFSET (Mesa fd5_draw.h). The built-in programs have FIRST
	 * in the fetch base (VFD_INDEX_OFFSET 0), compiled ones in VFD_INDEX_OFFSET.
	 */
	if (cb->idx) {
		pkt7(cb, 56, 7); put(cb, prim | (0u << 6) | (cb->idx32 ? 2u : 1u) << 10);       /* DI_SRC_SEL_DMA, INDEX4_SIZE */
		put(cb, cb->instances ? cb->instances : 1); put(cb, count); put(cb, 0);
		put(cb, (uint32_t)cb->idx); put(cb, (uint32_t)(cb->idx >> 32)); put(cb, cb->idxmax);
	} else {
		pkt7(cb, 56, 3); put(cb, prim | (2u << 6));     /* auto index */
		put(cb, cb->instances ? cb->instances : 1); put(cb, count);
	}
	cb->instances = 0;
	cb->idx = 0;
	if (!compiled) {
		pkt7(cb, CP_WAIT_FOR_IDLE, 0);
	}
}

/*
 * Copies (Mesa fd5_blitter.c, MIT; the register values the kernel's "gpu
 * blit" proved on boot 200). The unit takes addresses and pitches in 64s and
 * 16384 pixels at most: an odd start is an x offset into the 64 bytes it lies
 * in, wide rows go in columns, and rows whose pitch is no multiple of 64 one
 * by one. Pixels are plain bytes, or 32-bit words when everything allows.
 */
static void
blit_rect(struct sg_cmdbuf *cb, uint32_t unit, uint64_t src, uint32_t sp, uint64_t dst, uint32_t dp, uint32_t w, uint32_t h)
{
	const uint32_t fmt = unit == 4 ? 48 : 3;                /* RB5_R8G8B8A8_UNORM, RB5_R8_UNORM (TFMT5 has the same numbers) */
	const uint32_t sx = (uint32_t)(src & 63) / unit, dx = (uint32_t)(dst & 63) / unit;
	src &= ~63ull;
	dst &= ~63ull;
	pkt7(cb, 0x6c, 1); put(cb, 5);                          /* CP_SET_RENDER_MODE BLIT2D */
	pkt4(cb, 0x2107, 9); put(cb, fmt); put64(cb, src); put(cb, sp >> 6 | 2u << 16);         /* RB_2D_SRC_INFO.. */
	for (int i = 0; i < 5; i++) {
		put(cb, 0);
	}
	reg1(cb, 0x2181, fmt);                                  /* GRAS_2D_SRC_INFO */
	pkt4(cb, 0x2110, 9); put(cb, fmt); put64(cb, dst); put(cb, dp >> 6 | 2u << 16);         /* RB_2D_DST_INFO.. */
	for (int i = 0; i < 5; i++) {
		put(cb, 0);
	}
	reg1(cb, 0x2182, fmt);                                  /* GRAS_2D_DST_INFO */
	pkt4(cb, 0x2000, 5); put(cb, fmt); put(cb, (sx + w) | h << 15); put64(cb, src); put(cb, (sp >> 6) << 9);  /* TPL1_A2D_SRC_* */
	reg1(cb, 0x2040, fmt << 3);                             /* SP_A2D_OUTPUT_INFO */
	pkt7(cb, 0x2c, 5); put(cb, 3);                          /* CP_BLIT SCALE (1:1) */
	put(cb, sx); put(cb, (sx + w - 1) | (h - 1) << 16);
	put(cb, dx); put(cb, (dx + w - 1) | (h - 1) << 16);
	pkt7(cb, 0x6c, 1); put(cb, 8);                          /* CP_SET_RENDER_MODE END2D */
}

void
sg_copy(struct sg_cmdbuf *cb, const struct sg_buffer *s, uint64_t so, uint64_t sp, uint32_t show,
    const struct sg_buffer *d, uint64_t dof, uint64_t dp, uint32_t dhow, uint64_t w, uint64_t h)
{
	if (w == 0 || h == 0) {
		return;
	}
	if (h == 1) {
		sp = dp = (w + 63) & ~63ull;
	}
	/* sizes first, so that nothing below can wrap */
	if (w > s->size || w > d->size || h > s->size || h > d->size || sp < w || dp < w || sp > s->size + 63 || dp > d->size + 63 ||
	    so > s->size || dof > d->size || so + (h - 1) * sp + w > s->size || dof + (h - 1) * dp + w > d->size) {
		cb->err = 1;
		return;
	}
	const uint32_t unit = ((so | dof | w | (h > 1 ? sp | dp : 0)) & 3) ? 1 : 4;
	const uint64_t cols = 0x3fc0ull * unit;
	const int whole = h == 1 || (!(sp & 63) && !(dp & 63) && sp < 0x400000 && dp < 0x400000);
	const uint64_t rows = h == 1 ? 1 : whole ? 0x3fc0 : 1;
	const uint64_t n = ((w + cols - 1) / cols) * ((h + rows - 1) / rows);
	if (n > cb->cap || !room(cb, (uint32_t)n * 52 + 64)) {
		cb->err = 1;
		return;
	}
	sg_use(cb, s, SG_READ | show);
	sg_use(cb, d, SG_WRITE | dhow);
	if (cb->draws++ == 0) {
		pkt7(cb, CP_EVENT_WRITE, 1); put(cb, 0x19);     /* PC_CCU_INVALIDATE_COLOR */
	} else {
		ccu_flush(cb);
	}
	reg1(cb, 0xe3b0, 1);                                    /* PC_POWER_CNTL */
	reg1(cb, 0xe4f0, 1);                                    /* VFD_POWER_CNTL */
	sg_barrier(cb);                                         /* the source may be what the GPU has just written */
	reg1(cb, 0x0cc7, 64u << 21);                            /* RB_CCU_CNTL: bypass */
	reg1(cb, 0xe140, 1u << 17);                             /* RB_CNTL: BYPASS */
	reg1(cb, 0xe141, 8);                                    /* RB_RENDER_CNTL */
	reg1(cb, 0x2100, 0x86000000u);                          /* RB_2D_BLIT_CNTL */
	reg1(cb, 0x2180, 0x86000000u);                          /* GRAS_2D_BLIT_CNTL */
	reg1(cb, 0x2184, 9);
	reg1(cb, 0x0cc6, 1u << 1);                              /* RB_MODE_CNTL */
	reg1(cb, 0x0ec2, 0xc);                                  /* SP_MODE_CNTL */
	reg1(cb, 0x0f02, 0x2c4);                                /* TPL1_MODE_CNTL */
	reg1(cb, 0x0e06, 2);                                    /* HLSQ_MODE_CNTL */
	reg1(cb, 0xe000, 0x181);                                /* GRAS_CL_CNTL */
	for (uint64_t y = 0; y < h; y += rows) {
		const uint64_t nh = h - y < rows ? h - y : rows;
		for (uint64_t x = 0; x < w; x += cols) {
			const uint64_t nw = w - x < cols ? w - x : cols;
			const uint64_t a = s->gpu + so + y * sp + x, b = d->gpu + dof + y * dp + x;
			/* one row: only the pitch's being enough matters */
			const uint64_t pa = whole && h > 1 ? sp : (((a & 63) + nw + 63) & ~63ull);
			const uint64_t pb = whole && h > 1 ? dp : (((b & 63) + nw + 63) & ~63ull);
			blit_rect(cb, unit, a, (uint32_t)pa, b, (uint32_t)pb, (uint32_t)(nw / unit), (uint32_t)nh);
		}
	}
	ccu_flush(cb);
	pkt7(cb, CP_EVENT_WRITE, 1); put(cb, CACHE_INVALIDATE);
}

int
sg_commit(struct sg_cmdbuf *cb)
{
	if (!room(cb, 16)) {
		return -1;
	}
	if (cb->draws) {
		ccu_flush(cb);
	}
	uint64_t end = cb->stream.gpu + (uint64_t)END_AT * 4;
	cb->stream.cpu[END_AT] = 0;
	pkt7(cb, CP_EVENT_WRITE, 4); put(cb, CACHE_FLUSH_TS); put64(cb, end); put(cb, 1);
	pkt7(cb, CP_WAIT_FOR_IDLE, 0);
	if (cb->err) {
		return -1;
	}
	struct MsmSubmitCmd cmd = { 1 /* MSM_SUBMIT_CMD_BUF */, 0, 0, cb->n * 4, 0, 0, 0 };
	struct MsmGemSubmit s = { 0 };
	s.nr_bos = cb->nbos;
	s.nr_cmds = 1;
	s.bos = (uint64_t)(uintptr_t)cb->bos;       /* bos[0] is the stream (reset puts it first) */
	s.cmds = (uint64_t)(uintptr_t)&cmd;
	int r = req(cb->dev, kGemSubmit, &s, sizeof(s));
	if (r == 0) {
		cb->fence = s.fence;
	}
	return r;
}

int
sg_wait(struct sg_cmdbuf *cb, uint64_t timeout_ns)
{
	struct MsmWaitFence w = { cb->fence, 0, deadline(timeout_ns), 0, 0 };
	int r = req(cb->dev, kWaitFence, &w, sizeof(w));
	if (r) {
		return r;
	}
	for (uint32_t i = 0; i < cb->nbos; i++) {
		if ((cb->bos[i].flags & SG_WRITE) && !(cb->bos[i].flags & SG_UNCHANGED)) {
			struct MsmGemCpuPrep p = { cb->bos[i].handle, 1, deadline(timeout_ns) };
			if ((r = req(cb->dev, kGemCpuPrep, &p, sizeof(p)))) {
				return r;
			}
		}
	}
	return 0;
}

uint32_t
sg_end_marker(const struct sg_cmdbuf *cb)
{
	return cb->stream.cpu[cb->cap];
}
