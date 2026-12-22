/*
 * mtldev: does Metal.framework give this program the SweetMetal device?
 * Calls MTLCreateSystemDefaultDevice() (kernel 0279 with sweetmetal=1, the
 * bundle tools/ios/SweetMetal.c in /System/Library/Extensions) and logs
 * what came back and its -name. Started by launchd as
 * /private/var/sweet-gputest, after the go file like sgtest.
 * Step two (boot 256): the fill kernel (cs_fill.asm, 4 workgroups of 64)
 * through Metal's own calls: a buffer, a queue, a command buffer, a compute
 * encoder, commit, waitUntilCompleted; the pipeline from ir3 words by
 * SweetMetal's private -sweetComputePipelineWithWords:count:fullRegisters:.
 * It installs the bundle first (the card file tool makes no directories):
 * /private/var/sweet-SweetMetal and /private/var/sweet-SweetMetal.plist,
 * uploaded over USB, are copied into /System/Library/Extensions/SweetMetal.bundle.
 */
#include "sgpu.h"
#include "cs_fill.h"

typedef struct objc_object *id;
typedef struct objc_selector *SEL;
extern id MTLCreateSystemDefaultDevice(void);
extern id objc_msgSend(void);
extern SEL sel_registerName(const char *);
extern int CFStringGetCString(const void *, char *, long, uint32_t);
extern int snprintf(char *, size_t, const char *, ...);
extern int usleep(unsigned int);
extern int access(const char *, int);
extern int unlink(const char *);
extern int open(const char *, int, ...);
extern long read(int, void *, unsigned long);
extern long write(int, const void *, unsigned long);
extern int close(int);
extern int mkdir(const char *, unsigned short);
extern void *dlopen(const char *, int);
extern char *dlerror(void);
extern void *objc_getClass(const char *);

#define BUNDLE "/System/Library/Extensions/SweetMetal.bundle"

static int
copy(const char *from, const char *to, int mode)
{
	static char buf[65536];
	int a = open(from, 0), b, r = 0;
	long n;
	if (a < 0) {
		return -1;
	}
	b = open(to, 0x601 /* O_WRONLY | O_CREAT | O_TRUNC */, mode);
	if (b < 0) {
		close(a);
		return -2;
	}
	while ((n = read(a, buf, sizeof(buf))) > 0) {
		if (write(b, buf, (unsigned long)n) != n) {
			r = -3;
			break;
		}
	}
	close(a);
	close(b);
	return n < 0 ? -4 : r;
}

#define GO "/private/var/sweet-go-compute"

typedef struct { uint64_t width, height, depth; } MTLSize;
#define SEL_(n) sel_registerName(n)

static void
metal_fill(struct sg_device *d, id dev)
{
	char t[120];
	const uint32_t K = 0x9e3779b1u, v = 0x6000;
	id buf = ((id (*)(id, SEL, uint64_t, uint64_t))objc_msgSend)(dev, SEL_("newBufferWithLength:options:"), 4096, 0);
	volatile uint32_t *p = buf ? ((volatile uint32_t *(*)(id, SEL))objc_msgSend)(buf, SEL_("contents")) : 0;
	id pso = ((id (*)(id, SEL, const uint32_t *, uint64_t, uint64_t))objc_msgSend)(dev,
	    SEL_("sweetComputePipelineWithWords:count:fullRegisters:"), cs_fill, CS_FILL_UNITS * 32, 5);
	id q = ((id (*)(id, SEL))objc_msgSend)(dev, SEL_("newCommandQueue"));
	id cb = q ? ((id (*)(id, SEL))objc_msgSend)(q, SEL_("commandBuffer")) : 0;
	id enc = cb ? ((id (*)(id, SEL))objc_msgSend)(cb, SEL_("computeCommandEncoder")) : 0;
	snprintf(t, sizeof(t), "mtldev: buffer %p (contents %p) pipeline %p queue %p command buffer %p encoder %p",
	    (void *)buf, (void *)p, (void *)pso, (void *)q, (void *)cb, (void *)enc);
	sg_log(d, t);
	if (!p || !pso || !enc) {
		return;
	}
	for (int i = 0; i < 1024; i++) {
		p[i] = 0xdeadbeef;
	}
	MTLSize g = { 4, 1, 1 }, l = { 64, 1, 1 };
	((void (*)(id, SEL, id))objc_msgSend)(enc, SEL_("setComputePipelineState:"), pso);
	((void (*)(id, SEL, const void *, uint64_t, uint64_t))objc_msgSend)(enc, SEL_("setBytes:length:atIndex:"), &v, 4, 0);
	((void (*)(id, SEL, id, uint64_t, uint64_t))objc_msgSend)(enc, SEL_("setBuffer:offset:atIndex:"), buf, 0, 1);
	((void (*)(id, SEL, MTLSize, MTLSize))objc_msgSend)(enc, SEL_("dispatchThreadgroups:threadsPerThreadgroup:"), g, l);
	((void (*)(id, SEL))objc_msgSend)(enc, SEL_("endEncoding"));
	uint64_t t0 = sg_now_ns();
	((void (*)(id, SEL))objc_msgSend)(cb, SEL_("commit"));
	((void (*)(id, SEL))objc_msgSend)(cb, SEL_("waitUntilCompleted"));
	uint64_t us = (sg_now_ns() - t0) / 1000;
	uint64_t st = ((uint64_t (*)(id, SEL))objc_msgSend)(cb, SEL_("status"));
	uint32_t good = 0, kept = 0;
	for (uint32_t i = 0; i < 1024; i++) {
		if (i < 256) {
			good += p[i] == i * K + v;
		} else {
			kept += p[i] == 0xdeadbeef;
		}
	}
	snprintf(t, sizeof(t), "mtldev: Metal compute: status %llu, %u of 256 right, %u of 768 canary, %llu us%s",
	    (unsigned long long)st, good, kept, (unsigned long long)us,
	    st == 4 && good == 256 && kept == 768 ? ": COMPUTE THROUGH METAL" : "");
	sg_log(d, t);
}

int
main(void)
{
	struct sg_device d;
	struct sg_buffer b;
	char t[120], n[64] = "?";
	int r = sg_open(&d);
	for (int i = 0; i < 300 && (r = sg_buffer_new(&d, &b, 4096)) == (int)0xe00002d8; i++) {
		usleep(1000000);
	}
	mkdir(BUNDLE, 0755);
	int c1 = copy("/private/var/sweet-SweetMetal", BUNDLE "/SweetMetal", 0755);
	int c2 = copy("/private/var/sweet-SweetMetal.plist", BUNDLE "/Info.plist", 0644);
	snprintf(t, sizeof(t), "mtldev: HakiosGPU %#x; bundle copied: %d %d; waiting for " GO, r, c1, c2);
	sg_log(&d, t);
	int go = 0;
	for (int i = 0; i < 1800 && !(go = access(GO, 0) == 0); i++) {
		usleep(1000000);
	}
	if (!go) {
		return 0;
	}
	unlink(GO);
	id dev = MTLCreateSystemDefaultDevice();
	if (dev) {
		id s = ((id (*)(id, SEL))objc_msgSend)(dev, sel_registerName("name"));
		if (s == 0 || !CFStringGetCString(s, n, sizeof(n), 0x08000100)) {
			snprintf(n, sizeof(n), "(no name)");
		}
	}
	snprintf(t, sizeof(t), "mtldev: MTLCreateSystemDefaultDevice() = %p, name %s%s", (void *)dev, dev ? n : "-",
	    dev ? ": METAL GIVES OUR DEVICE" : "");
	sg_log(&d, t);
	if (dev) {
		metal_fill(&d, dev);
	}
	/* boot 246: nil, and no sign the bundle was loaded: load it by hand and ask the loader why not */
	void *h = dlopen(BUNDLE "/SweetMetal", 2 /* RTLD_NOW */);
	const char *e = h ? "" : dlerror();
	snprintf(t, sizeof(t), "mtldev: dlopen %p %.70s", h, e ? e : "(no error)");
	sg_log(&d, t);
	if (!h && e) {
		for (int i = 70; i < 400 && e[i - 1]; i += 100) {
			snprintf(t, sizeof(t), "mtldev:   %.100s", e + i);
			sg_log(&d, t);
		}
	}
	snprintf(t, sizeof(t), "mtldev: classes _MTLDevice %p SweetMetalDevice %p", objc_getClass("_MTLDevice"),
	    objc_getClass("SweetMetalDevice"));
	sg_log(&d, t);
	if (h) {
		dev = MTLCreateSystemDefaultDevice();
		snprintf(t, sizeof(t), "mtldev: after dlopen, MTLCreateSystemDefaultDevice() = %p", (void *)dev);
		sg_log(&d, t);
	}
	sg_close(&d);
	return 0;
}
