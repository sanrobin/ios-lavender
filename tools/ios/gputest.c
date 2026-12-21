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
	IOServiceClose(c);
	return 0;
}
