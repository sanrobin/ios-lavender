/*
 * sgpu: see sgpu.h. The request layouts are Linux msm_drm.h's, numbered as
 * hakios-metal's gpu.hpp numbers them (MIT); the PM4 header formulas are
 * Mesa's freedreno_pm4.h (MIT).
 */
#include "sgpu.h"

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
enum {
	kGemClose = 0x09, kGetParam = 0x40, kGemNew = 0x42, kGemInfo = 0x43, kGemCpuPrep = 0x44,
	kGemSubmit = 0x46, kWaitFence = 0x47, kSweetLog = 0x7f,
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
		cb->err = 1;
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
	cb->err = 0;
	sg_use(cb, &cb->stream, SG_READ | SG_WRITE);
	pkt7(cb, CP_EVENT_WRITE, 1); put(cb, CACHE_INVALIDATE);
	pkt7(cb, CP_WAIT_FOR_IDLE, 0);
}

void
sg_use(struct sg_cmdbuf *cb, const struct sg_buffer *b, uint32_t how)
{
	for (uint32_t i = 0; i < cb->nbos; i++) {
		if (cb->bos[i].handle == b->handle) {
			cb->bos[i].flags |= how;
			return;
		}
	}
	if (cb->nbos == SG_MAX_BOS) {
		cb->err = 1;
		return;
	}
	cb->bos[cb->nbos].flags = how;
	cb->bos[cb->nbos].handle = b->handle;
	cb->bos[cb->nbos].presumed = 0;
	cb->nbos++;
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

int
sg_commit(struct sg_cmdbuf *cb)
{
	if (!room(cb, 8)) {
		return -1;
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
		if (cb->bos[i].flags & SG_WRITE) {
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
