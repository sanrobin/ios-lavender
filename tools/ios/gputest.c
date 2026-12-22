/*
 * gputest: draw one triangle from a user program through the kernel's
 * HakiosGPU service (iokit/Kernel/arm/SweetGPU.cpp, patch 0269), the way
 * hakios-metal's IOKit transport talks to it: msm DRM requests as struct
 * methods, buffers mapped as client memory.
 *
 * Build (WSL): tools/ios/build.sh. Runs as root (the service refuses
 * others), started by launchd (tools/ios/add-launchd-job.py). The result
 * goes to stdout and, through request 0x7f, to the kernel log.
 */
#include <stdint.h>
#include <stddef.h>
#include "tri_state.h"
#include "cs_fill.h"
#include "csk.h"

/* --- the few system calls used (libSystem and IOKit stubs: tools/ios/libSystem.tbd, IOKit.tbd) --- */
typedef unsigned int mach_port_t;
typedef mach_port_t io_object_t, io_service_t, io_connect_t;
typedef int kern_return_t;
typedef struct __CFDictionary *CFMutableDictionaryRef;
extern mach_port_t mach_task_self_;
extern int printf(const char *, ...);
extern int snprintf(char *, size_t, const char *, ...);
extern uint64_t mach_continuous_time(void);
extern int usleep(unsigned int);
extern int access(const char *, int);
extern int unlink(const char *);
struct mach_timebase_info { uint32_t numer, denom; };
extern kern_return_t mach_timebase_info(struct mach_timebase_info *);
extern CFMutableDictionaryRef IOServiceMatching(const char *);
extern io_service_t IOServiceGetMatchingService(mach_port_t, CFMutableDictionaryRef);
extern kern_return_t IOServiceOpen(io_service_t, mach_port_t, uint32_t, io_connect_t *);
extern kern_return_t IOServiceClose(io_connect_t);
extern kern_return_t IOObjectRelease(io_object_t);
extern kern_return_t IOConnectCallStructMethod(io_connect_t, uint32_t, const void *, size_t, void *, size_t *);
extern kern_return_t IOConnectMapMemory64(io_connect_t, uint32_t, mach_port_t, uint64_t *, uint64_t *, uint32_t);

/* --- msm_drm.h requests (gpu.hpp numbering) --- */
struct MsmTimespec { int64_t seconds, nanoseconds; };
struct MsmParam { uint32_t pipe, param; uint64_t value; uint32_t len, pad; };
struct MsmGemNew { uint64_t size; uint32_t flags, handle; };
struct MsmGemInfo { uint32_t handle, info; uint64_t value; uint32_t len, pad; };
struct MsmGemCpuPrep { uint32_t handle, op; struct MsmTimespec timeout; };
struct MsmSubmitCmd { uint32_t type, submit_idx, submit_offset, size, pad, nr_relocs; uint64_t relocs; };
struct MsmSubmitBo { uint32_t flags, handle; uint64_t presumed; };
struct MsmGemSubmit {
	uint32_t flags, fence, nr_bos, nr_cmds;
	uint64_t bos, cmds;
	int32_t fence_fd;
	uint32_t queueid;
	uint64_t in_syncobjs, out_syncobjs;
	uint32_t nr_in_syncobjs, nr_out_syncobjs, syncobj_stride, pad;
};
struct SweetLog { char text[120]; };
enum { kGetParam = 0x40, kGemNew = 0x42, kGemInfo = 0x43, kGemCpuPrep = 0x44, kGemSubmit = 0x46, kSweetLog = 0x7f };

static io_connect_t c;

static int
req(uint32_t n, void *s, size_t size)
{
	size_t out = size;
	return IOConnectCallStructMethod(c, n, s, size, s, &out);
}

static void
say(const char *t)
{
	struct SweetLog l;
	int i;
	for (i = 0; t[i] && i < 119; i++) {
		l.text[i] = t[i];
	}
	l.text[i] = 0;
	printf("gputest: %s\n", t);
	(void)req(kSweetLog, &l, sizeof(l));
}

struct bo { uint32_t handle; uint64_t iova, size; volatile uint32_t *cpu; };

static int
bo_new(struct bo *b, uint64_t size)
{
	struct MsmGemNew n = { size, 0, 0 };
	struct MsmGemInfo i = { 0, 1, 0, 0, 0 };
	uint64_t addr = 0, sz = 0;
	int r = req(kGemNew, &n, sizeof(n));
	if (r) {
		return r;
	}
	i.handle = n.handle;
	if ((r = req(kGemInfo, &i, sizeof(i)))) {
		return r;
	}
	if ((r = IOConnectMapMemory64(c, n.handle, mach_task_self_, &addr, &sz, 1 /* kIOMapAnywhere */))) {
		return r;
	}
	b->handle = n.handle;
	b->iova = i.value;
	b->size = sz;
	b->cpu = (volatile uint32_t *)(uintptr_t)addr;
	return 0;
}

/* --- PM4 --- */
static volatile uint32_t *cs;
static uint32_t csn;

static uint32_t
parity(uint32_t v)
{
	return (0x9669 >> (0xf & (v ^ (v >> 4) ^ (v >> 8) ^ (v >> 12) ^ (v >> 16) ^ (v >> 20) ^ (v >> 24) ^ (v >> 28)))) & 1;
}
static void put(uint32_t v) { cs[csn++] = v; }
static void pkt4(uint32_t reg, uint32_t cnt) { put(0x40000000u | cnt | (parity(cnt) << 7) | ((reg & 0x3ffff) << 8) | (parity(reg) << 27)); }
static void pkt7(uint32_t op, uint32_t cnt) { put(0x70000000u | cnt | (parity(cnt) << 15) | ((op & 0x7f) << 16) | (parity(op) << 23)); }
static void reg1(uint32_t reg, uint32_t v) { pkt4(reg, 1); put(v); }

#define W 256

static uint64_t
deadline_ns(uint64_t add)
{
	struct mach_timebase_info tb;
	mach_timebase_info(&tb);
	return mach_continuous_time() * tb.numer / tb.denom + add;
}

/*
 * Stage two: compute dispatches from userland. Boots 227-238: cs_fill (4
 * workgroups of 64) never finished: first a CP opcode error with the shader
 * inline (67 dwords), then, loaded from memory, an idle GPU whose fence
 * never came. So each variant below waits 1 s at most (the kernel marks
 * the GPU hung only after 2 s, which would stop the rest), from the
 * simplest up:
 *   0: no dispatch, only the state and the cache flush
 *   1: the kernel's "gpu cs" shader (1 invocation, c0.xy = address, c0.z = value), from memory
 *   2: the same, inline (as the kernel does it from the ring)
 *   3: cs_fill, 1 workgroup of 64, from memory
 *   4: cs_fill, 4 workgroups of 64, from memory
 * Registers per Mesa's fd5_compute.c (MIT).
 */
static const uint32_t cs_one[32] = {
	0x00000000, 0x20244000, 0x00000001, 0x20244001, /* mov.f32f32 r0.x/y, c0.x/y */
	0x00000002, 0x20244002, 0x00000000, 0x00000500, /* mov r0.z, c0.z; (rpt5)nop */
	0x01800004, 0xc0c60100, 0x00000000, 0x03000000, /* stg.u32 g[r0.x], r0.z, 1; end */
};

static int
cs_variant(int v, struct bo *cmd, struct bo *mem, struct bo *out)
{
	char t[120];
	const uint32_t canary = 0xdeadbeef, cval = 0x1234 + (uint32_t)v, K = 0x9e3779b1u;
	/*
	 * Boot 239: 0, 1 and 2 ran (the first compute from userland: 1 of 1
	 * right, canary kept), 3 and 4 never finished (CP opcode error after).
	 * So 5..8 take the differences of 3 one at a time:
	 *   5: cs_one, 64 invocations in 1 workgroup (all store the same word)
	 *   6: cs_one, 1 invocation, with cs_fill's registers (5 full regs,
	 *      branchstack 3, wgid r1.x / local id r0.x, HLSQ_CS_CNTL_1 = 1)
	 *   7: cs_fill, 1 invocation, cs_fill's registers
	 *   8: = 3, cs_fill over 64 (the run stops at the first hang)
	 */
	/*
	 * Boot 240: 1, 5, 6 ran; 7 (cs_fill's instructions, 1 invocation) did
	 * not. 10..14 (tools/ios/csk/k_a..k_e.asm) add them one at a time, each
	 * one invocation with cs_fill's registers, storing r3.x at c1.xy.
	 */
	const int kv = v >= 10 && v <= 16;   /* 15: k_f, 16: k_g */
	/* 17: cs_fill_c, 4 workgroups, the workgroup id from c2.x (boot 242: through r1.x, 76 of 256) */
	/* 19: WGIDCONSTID 2, read c2.x; 20: WGIDCONSTID 8, read c8.x (unit vec4?) */
	const int wc = v == 17 || v == 19 || v == 20;
	const uint32_t wgcid = v == 19 ? 2u : 8u;
	/* 18: cs_fill_l16 (gid = wgid * 16 + lid), 16 workgroups of 16 */
	const int l16 = v == 18;
	static const uint32_t *const kprog[7] = { k_a, k_b, k_c, k_d, k_e, k_f, k_g };
	const int fill = v == 3 || v == 4 || v == 7 || v == 8 || kv || wc || l16, cfg = fill || v == 6;
	const int groups = v == 4 || wc ? 4 : l16 ? 16 : 1, local = v == 5 || v == 3 || v == 4 || v == 8 || wc ? 64 : l16 ? 16 : 1, inl = v == 2;
	const uint32_t *prog = l16 ? cs_fill_l16 : v == 20 ? cs_fill_c8 : wc ? cs_fill_c : kv ? kprog[v - 10] : fill ? cs_fill : cs_one;
	const uint32_t units = l16 ? CS_FILL_L16_UNITS : wc ? CS_FILL_C_UNITS : kv ? 1 : fill ? CS_FILL_UNITS : 1;
	/* each variant its own shader address, and CACHE_INVALIDATE first: boot 242 (second run)
	 * hung cs 8 right after cs 1 had run from the same address; it had run after cs 7 (the same program) */
	const uint32_t shoff = 0x1000 + (uint32_t)v * 0x100;
	uint64_t sh = mem->iova + shoff, flag = mem->iova + 0x3f00;
	for (int i = 0; i < 1024; i++) {
		out->cpu[i] = canary;
	}
	for (unsigned i = 0; i < units * 32; i++) {
		mem->cpu[shoff / 4 + i] = prog[i];
	}
	mem->cpu[0x3f00 / 4] = 0;
	cs = cmd->cpu;
	csn = 0;
	pkt7(0x46, 1); put(31);                 /* CACHE_INVALIDATE (UCHE) */
	pkt7(0x26, 0);
	if (v > 0) {
		reg1(0xe580, 0);                /* SP_SP_CNTL */
		reg1(0xe784, 0x880);            /* HLSQ_CONTROL_0: CS TWO_QUADS */
		reg1(0xe5f0, cfg ? (5u << 10) | (3u << 25) | 6u : (1u << 10) | 6u);     /* SP_CS_CTRL_REG0 */
		reg1(0xe790, 1);                /* HLSQ_CS_CONFIG: enabled */
		reg1(0xe796, units << 1);       /* HLSQ_CS_CNTL: INSTRLEN */
		reg1(0xe589, 1);                /* SP_CS_CONFIG: enabled */
		pkt4(0xe7dc, 2); put(4); put(units);    /* HLSQ_CS_CONSTLEN, HLSQ_CS_INSTRLEN */
		/* CONSTLEN 4, not 1: boot 242 (after 241) ran k_f (address in c0) and hung on k_g (the
		 * same through c1); if the unit is a vec4, 1 gave the shader c0 alone */
		pkt4(0xe5f3, 2); put((uint32_t)sh); put((uint32_t)(sh >> 32));  /* SP_CS_OBJ_START */
		reg1(0xe78a, 0x1f00000);        /* HLSQ_UPDATE_CNTL */
		pkt4(0xe7b7, 2);                /* HLSQ_CS_CNTL_0/1 */
		if (cfg) {
			put((wc ? wgcid : 0xc0u) |  /* workgroup id: shared r48.x */ (0xfcu << 8) | (0xfcu << 16) | (0u << 24));
			put(0);         /* HLSQ_CS_CNTL_1: WORKITEMRASTORDER_LINEAR (1 is tiled: boot 242, only lid 0 of each wave wrote in workgroups after the first) */
		} else {
			put(0xfcfcfcfcu); put(0);
		}
		if (inl) {
			pkt7(48, 3 + units * 32); put((13u << 18) | (units << 22)); put(0); put(0);
			for (unsigned i = 0; i < units * 32; i++) {
				put(mem->cpu[shoff / 4 + i]);
			}
		} else {
			pkt7(48, 3); put((2u << 16) | (13u << 18) | (units << 22));
			put((uint32_t)sh & ~3u); put((uint32_t)(sh >> 32));
		}
		pkt7(48, 3 + 8);                /* CP_LOAD_STATE4: CS constants c0, c1 */
		put((13u << 18) | (2u << 22)); put(1); put(0);
		if (fill && v != 15) {
			put(cval); put(0); put(0); put(0);
			put((uint32_t)out->iova); put((uint32_t)(out->iova >> 32)); put(0); put(0);
		} else {
			put((uint32_t)out->iova); put((uint32_t)(out->iova >> 32)); put(cval); put(0);
			put(0); put(0); put(0); put(0);
		}
		reg1(0xe751, 0);                /* TPL1_CS_TEX_COUNT */
		pkt4(0xe7b0, 7);                /* HLSQ_CS_NDRANGE */
		put(1u | ((uint32_t)(local - 1) << 2)); put((uint32_t)(local * groups)); put(0); put(1); put(0); put(1); put(0);
		pkt4(0xe7b9, 3); put(1); put(1); put(1);
		pkt7(51, 4); put(0); put((uint32_t)groups); put(1); put(1);    /* CP_EXEC_CS */
		pkt7(0x26, 0);
	}
	pkt7(0x46, 4); put(4);                  /* CACHE_FLUSH_TS: 1 -> mem + 0xc00 */
	put((uint32_t)flag); put((uint32_t)(flag >> 32)); put(1);
	pkt7(0x26, 0);

	struct MsmSubmitBo bos[3] = { { 1, cmd->handle, 0 }, { 3, mem->handle, 0 }, { 3, out->handle, 0 } };
	struct MsmSubmitCmd cmds[1] = { { 1, 0, 0, csn * 4, 0, 0, 0 } };
	struct MsmGemSubmit sub = { 0 };
	sub.nr_bos = 3;
	sub.nr_cmds = 1;
	sub.bos = (uint64_t)(uintptr_t)bos;
	sub.cmds = (uint64_t)(uintptr_t)cmds;
	uint64_t t0 = mach_continuous_time();
	int r = req(kGemSubmit, &sub, sizeof(sub));
	if (r) {
		snprintf(t, sizeof(t), "cs %d: submit %#x", v, r);
		say(t);
		return -1;
	}
	uint64_t dl = deadline_ns(1000000000ull);      /* 1 s: below the kernel's 2 s hang mark */
	struct MsmGemCpuPrep prep = { out->handle, 1, { (int64_t)(dl / 1000000000ull), (int64_t)(dl % 1000000000ull) } };
	r = req(kGemCpuPrep, &prep, sizeof(prep));
	struct MsmGemCpuPrep prep2 = { mem->handle, 1, { (int64_t)(dl / 1000000000ull), (int64_t)(dl % 1000000000ull) } };
	(void)req(kGemCpuPrep, &prep2, sizeof(prep2));
	struct mach_timebase_info tb;
	mach_timebase_info(&tb);
	uint64_t us = (mach_continuous_time() - t0) * tb.numer / tb.denom / 1000;
	uint32_t n = fill ? (uint32_t)(local * groups) : 1, good = 0, kept = 0;
	for (uint32_t i = 0; i < 1024; i++) {
		uint32_t x = 4 * cval, d = (x & 0xffff) * (K & 0xffff);
		uint32_t kwant[7] = { cval, 2 * cval, x, d, d + (((x & 0xffff) * (K >> 16)) << 16), cval, cval };
		uint32_t want = kv ? kwant[v - 10] : fill ? i * K + cval : cval;
		if (i < n) {
			good += out->cpu[i] == want;
		} else {
			kept += out->cpu[i] == canary;
		}
	}
	snprintf(t, sizeof(t), "cs %d: %u dwords fence %u prep %#x %llu us, flag %u: %u of %u right, %u of %u canary, [0] %08x",
	    v, csn, sub.fence, r, (unsigned long long)us, mem->cpu[0x3f00 / 4], good, v ? n : 0, kept, 1024 - n, out->cpu[0]);
	say(t);
	usleep(100000);                         /* late stores? read again after 100 ms */
	(void)req(kGemCpuPrep, &prep2, sizeof(prep2));
	struct MsmGemCpuPrep prep3 = { out->handle, 1, { (int64_t)(dl / 1000000000ull) + 2, 0 } };
	(void)req(kGemCpuPrep, &prep3, sizeof(prep3));
	uint32_t good2 = 0;
	for (uint32_t i = 0; i < n; i++) {
		good2 += out->cpu[i] == (fill ? i * K + cval : cval);
	}
	if (fill && groups > 1 && good == n && kept == 1024 - n) {
		snprintf(t, sizeof(t), "cs %d: COMPUTE FROM USERLAND: %d workgroups of %d, every slot right", v, groups, local);
		say(t);
	}
	if (good2 != good) {
		snprintf(t, sizeof(t), "cs %d: after 100 ms %u of %u right (late stores)", v, good2, n);
		say(t);
	}
	if (groups > 1) {                       /* which slots: one bit per 8 words, groups 0..3 */
		uint32_t m[4] = { 0 };
		for (uint32_t i = 0; i < 256; i++) {
			if (out->cpu[i] == i * K + cval) {
				m[i / 64] |= 1u << ((i % 64) / 8);
			}
		}
		snprintf(t, sizeof(t), "cs %d: right per 8 words: %02x %02x %02x %02x; [64] %08x want %08x, [65] %08x [128] %08x",
		    v, m[0], m[1], m[2], m[3], out->cpu[64], 64 * K + cval, out->cpu[65], out->cpu[128]);
		say(t);
	}
	return r == 0 ? 0 : -1;
}

static void
compute(struct bo *cmd, struct bo *mem)
{
	char t[120];
	struct bo out;
	int r = bo_new(&out, 4096);
	if (r) {
		snprintf(t, sizeof(t), "compute: buffer %#x", r);
		say(t);
		return;
	}
	static const int order[] = { 1, 8, 4, 18, 4 };
	for (unsigned i = 0; i < sizeof(order) / sizeof(order[0]); i++) {
		if (cs_variant(order[i], cmd, mem, &out)) {
			say("compute: stopped at the first variant that did not finish");
			break;
		}
		usleep(200000);
	}
}

int
main(void)
{
	char t[120];
	io_service_t s = IOServiceGetMatchingService(0, IOServiceMatching("HakiosGPU"));
	if (s == 0) {
		printf("gputest: no HakiosGPU service\n");
		return 1;
	}
	int r = IOServiceOpen(s, mach_task_self_, 0, &c);
	IOObjectRelease(s);
	if (r) {
		printf("gputest: IOServiceOpen: %#x\n", r);
		return 1;
	}
	struct MsmParam p = { 1, 3, 0, 0, 0 };
	r = req(kGetParam, &p, sizeof(p));
	snprintf(t, sizeof(t), "opened HakiosGPU, chip id %#llx (%#x)", (unsigned long long)p.value, r);
	say(t);

	struct bo rt, mem, cmd;
	/* launchd may start this before the kernel has the GPU running: kIOReturnNotReady until then */
	for (int i = 0; i < 300 && (r = bo_new(&rt, W * W * 4)) == (int)0xe00002d8; i++) {
		usleep(1000000);
	}
	if (r || (r = bo_new(&mem, 16384)) || (r = bo_new(&cmd, 16384))) {
		snprintf(t, sizeof(t), "buffer: %#x", r);
		say(t);
		return 1;
	}
	snprintf(t, sizeof(t), "buffers: rt %#llx mem %#llx cmd %#llx", (unsigned long long)rt.iova,
	    (unsigned long long)mem.iova, (unsigned long long)cmd.iova);
	say(t);

	static const uint32_t vs[6] = { 0, 0, 0, 0, 0, 0x03000000 };   /* nop, nop, end */
	static const uint32_t fs[12] = {
		0x00000000, 0x20244000, 0x00000001, 0x20244001,         /* mov.f32f32 r0.x/y, c0.x/y */
		0x00000002, 0x20244002, 0x00000003, 0x20244003,         /* r0.z/w */
		0x00000000, 0x00000500, 0x00000000, 0x03000000,         /* (rpt5)nop, end */
	};
	static const uint32_t vtx[12] = {
		0xbf000000, 0x3f000000, 0, 0x3f800000,                  /* (-0.5,  0.5): pointing down */
		0x3f000000, 0x3f000000, 0, 0x3f800000,                  /* ( 0.5,  0.5) */
		0x00000000, 0xbf000000, 0, 0x3f800000,                  /* ( 0.0, -0.5) */
	};
	static const uint32_t col[4] = { 0, 0x3f800000, 0x3f800000, 0x3f800000 };     /* cyan */
	const uint32_t want = 0xffffff00u;
	for (int i = 0; i < 64; i++) {
		mem.cpu[i] = i < 6 ? vs[i] : 0;
		mem.cpu[64 + i] = i < 12 ? fs[i] : 0;
	}
	for (int i = 0; i < 12; i++) {
		mem.cpu[128 + i] = vtx[i];
	}
	for (int i = 0; i < W * W; i++) {
		rt.cpu[i] = 0x11223344;
	}

	cs = cmd.cpu;
	csn = 0;
	pkt7(0x46, 1); put(0x19);               /* PC_CCU_INVALIDATE_COLOR */
	reg1(0xe3b0, 1);                        /* PC_POWER_CNTL */
	reg1(0xe4f0, 1);                        /* VFD_POWER_CNTL */
	pkt7(0x26, 0);                          /* CP_WAIT_FOR_IDLE */
	reg1(0x0cc7, 64u << 21);                /* RB_CCU_CNTL: bypass */
	reg1(0xe140, 1u << 17);                 /* RB_CNTL: BYPASS */
	pkt7(0x6c, 5); put(1); put(0); put(0); put(0); put(0);  /* CP_SET_RENDER_MODE BYPASS */
	pkt7(100, 1); put(1);                   /* CP_SET_VISIBILITY_OVERRIDE */
	for (unsigned i = 0; i < sizeof(tri_state) / sizeof(tri_state[0]);) {
		uint32_t cnt = tri_state[i + 1];
		pkt4(tri_state[i], cnt);
		for (uint32_t j = 0; j < cnt; j++) {
			uint32_t at = i + 2 + j;
			uint64_t a = at == TRI_RT_AT || at == TRI_RT_AT + 1 ? rt.iova :
			    at == TRI_VS_AT || at == TRI_VS_AT + 1 ? mem.iova :
			    at == TRI_FS_AT || at == TRI_FS_AT + 1 ? mem.iova + 0x100 :
			    at == TRI_VB_AT || at == TRI_VB_AT + 1 ? mem.iova + 0x200 : 0;
			if (at == TRI_RT_AT || at == TRI_VS_AT || at == TRI_FS_AT || at == TRI_VB_AT) {
				put((uint32_t)a);
			} else if (at == TRI_RT_AT + 1 || at == TRI_VS_AT + 1 || at == TRI_FS_AT + 1 || at == TRI_VB_AT + 1) {
				put((uint32_t)(a >> 32));
			} else {
				put(tri_state[at]);
			}
		}
		i += 2 + cnt;
	}
	pkt7(48, 3 + 32); put((8u << 18) | (1u << 22)); put(0); put(0);        /* VS program */
	for (int i = 0; i < 32; i++) {
		put(mem.cpu[i]);
	}
	pkt7(48, 3 + 32); put((12u << 18) | (1u << 22)); put(0); put(0);       /* FS program */
	for (int i = 0; i < 32; i++) {
		put(mem.cpu[64 + i]);
	}
	pkt7(48, 3 + 4); put((12u << 18) | (1u << 22)); put(1); put(0);        /* FS c0 */
	for (int i = 0; i < 4; i++) {
		put(col[i]);
	}
	pkt7(56, 3); put(4u | (2u << 6)); put(1); put(3);                      /* draw 3 vertices */
	pkt7(0x26, 0);

	struct MsmSubmitBo bos[3] = { { 1, cmd.handle, 0 }, { 1, mem.handle, 0 }, { 3, rt.handle, 0 } };
	struct MsmSubmitCmd cmds[1] = { { 1, 0, 0, csn * 4, 0, 0, 0 } };
	struct MsmGemSubmit sub = { 0 };
	sub.nr_bos = 3;
	sub.nr_cmds = 1;
	sub.bos = (uint64_t)(uintptr_t)bos;
	sub.cmds = (uint64_t)(uintptr_t)cmds;
	uint64_t t0 = mach_continuous_time();
	r = req(kGemSubmit, &sub, sizeof(sub));
	snprintf(t, sizeof(t), "submit of %u dwords: %#x, fence %u", csn, r, sub.fence);
	say(t);
	if (r) {
		return 1;
	}
	struct mach_timebase_info tb;
	mach_timebase_info(&tb);
	uint64_t now = mach_continuous_time() * tb.numer / tb.denom + 2000000000ull;    /* deadline: 2 s */
	struct MsmGemCpuPrep prep = { rt.handle, 1, { (int64_t)(now / 1000000000ull), (int64_t)(now % 1000000000ull) } };
	r = req(kGemCpuPrep, &prep, sizeof(prep));
	uint64_t us = (mach_continuous_time() - t0) * tb.numer / tb.denom / 1000;
	uint32_t hit = 0, untouched = 0, other = 0;
	for (int i = 0; i < W * W; i++) {
		uint32_t v = rt.cpu[i];
		hit += v == want;
		untouched += v == 0x11223344;
		other += v != want && v != 0x11223344;
	}
	snprintf(t, sizeof(t), "cpu_prep %#x after %llu us: %u pixels %08x, %u untouched, %u other%s", r,
	    (unsigned long long)us, hit, want, untouched, other, hit > 4000 && hit < 12000 ? ": TRIANGLE FROM USERLAND" : "");
	say(t);
	/*
	 * Boots 227-236: the compute dispatch hangs the GPU and, on most boots,
	 * the phone with it. It now waits (up to 30 min) for a go file, made
	 * over USB with tools/sweet-file.py once the PC is recording the live log.
	 */
	say("compute: waiting for /private/var/sweet-go-compute");
	int go = 0;
	for (int i = 0; i < 1800 && !(go = access("/private/var/sweet-go-compute", 0) == 0); i++) {
		usleep(1000000);
	}
	if (!go) {
		say("compute: no go file, skipped");
		IOServiceClose(c);
		return 0;
	}
	unlink("/private/var/sweet-go-compute");       /* one run per go file */
	say("compute: go");
	usleep(2000000);
	compute(&cmd, &mem);
	IOServiceClose(c);
	return 0;
}
