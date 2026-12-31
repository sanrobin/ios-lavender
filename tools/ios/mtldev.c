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
 * Step three (boot 258): drawing through Metal: a 256x256 BGRA8 texture
 * (MTLTextureDescriptor), a render pass (MTLRenderPassDescriptor) that
 * clears it to blue, a red triangle (-setVertexBytes:, -setFragmentBytes:,
 * -drawPrimitives:), then -getBytes: and a count of the pixels.
 * Step four (boot 264): IOSurfaces as render targets (kernel 0280): the
 * surfaces the GPU can reach (contiguous) are listed; the largest 32-bit
 * one (the panel's, if it is among them) is taken through
 * IOSurfaceLookup + -newTextureWithDescriptor:iosurface:plane: and a cyan
 * triangle is drawn into it, over what it holds (load action Load).
 * It installs the bundle first (the card file tool makes no directories):
 * /private/var/sweet-SweetMetal and /private/var/sweet-SweetMetal.plist,
 * uploaded over USB, are copied into /System/Library/Extensions/SweetMetal.bundle.
 */
#include "sgpu.h"
#include "cs_fill.h"
#include "cs_copy.h"

typedef struct objc_object *id;
typedef struct objc_selector *SEL;
extern id MTLCreateSystemDefaultDevice(void);
extern id objc_msgSend(void);
extern SEL sel_registerName(const char *);
extern int CFStringGetCString(const void *, char *, long, uint32_t);
extern int snprintf(char *, size_t, const char *, ...);
extern int usleep(unsigned int);
extern int access(const char *, int);
extern int strcmp(const char *, const char *);
extern int strncmp(const char *, const char *, unsigned long);
extern char *strstr(const char *, const char *);
extern unsigned long strlen(const char *);
extern int unlink(const char *);
extern int open(const char *, int, ...);
extern long read(int, void *, unsigned long);
extern long write(int, const void *, unsigned long);
extern int close(int);
extern int mkdir(const char *, unsigned short);
extern void *dlopen(const char *, int);
extern void *dlsym(void *, const char *);
extern char *dlerror(void);
extern id objc_getClass(const char *);
extern id object_getClass(id);
extern id class_getSuperclass(id);
extern const char *class_getName(id);
extern void **class_copyMethodList(id, unsigned int *);
extern void **class_copyIvarList(id, unsigned int *);
extern SEL method_getName(void *);
extern const char *sel_getName(SEL);
extern const char *method_getTypeEncoding(void *);
extern const char *ivar_getName(void *);
extern const char *ivar_getTypeEncoding(void *);
extern long ivar_getOffset(void *);
extern void *IOSurfaceLookup(uint32_t);
extern void *IOSurfaceCreate(id);
extern int IOSurfaceLock(void *, uint32_t, uint32_t *), IOSurfaceUnlock(void *, uint32_t, uint32_t *);
extern void *IOSurfaceGetBaseAddress(void *);
extern int memorystatus_control(uint32_t, int32_t, uint32_t, void *, size_t);
extern int getpid(void);
extern int rename(const char *, const char *);
extern int execv(const char *, char *const *);
extern int posix_spawn(int *, const char *, const void *, const void *, char *const *, char *const *);
extern int waitpid(int, int *, int);
extern void ls_register_posters(struct sg_device *, int);
extern void ls_query(struct sg_device *);
extern void ls_rebuild(struct sg_device *);
extern void app_list(struct sg_device *);
extern void app_open(struct sg_device *, const char *);
extern void xpc_wake(struct sg_device *, const char *);
extern void disk_speed(struct sg_device *);
extern void gestalt_ask(struct sg_device *, const char *);
extern void ls_register_list(struct sg_device *);
extern void ca_test(struct sg_device *, id);        /* catest.c */
extern void sound_test(struct sg_device *), hal_test(struct sg_device *), mic_test(struct sg_device *), receiver_test(struct sg_device *);          /* sndtest.c */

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
	/* a new file renamed over the old one: other processes may have the old one mapped */
	char tmp[256];
	snprintf(tmp, sizeof(tmp), "%s.new", to);
	b = open(tmp, 0x601 /* O_WRONLY | O_CREAT | O_TRUNC */, mode);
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
	r = n < 0 ? -4 : r;
	return r ? r : rename(tmp, to) ? -5 : 0;
}

/*
 * Go file "wpr" (tools/sweet-wallpaper.py): /private/var/sweet-wp.txt, one a line,
 * "put FROM TO" or "undo TO". Only inside /Library/Wallpaper, only from our own
 * files; the first file replaced is kept as TO.sweet-orig and never overwritten.
 */
static void
wallpaper(struct sg_device *d)
{
	static char b[4096];
	int f = open("/private/var/sweet-wp.txt", 0);
	long n = f < 0 ? 0 : read(f, b, sizeof(b) - 1);
	if (f >= 0) {
		close(f);
	}
	for (long i = 0; i < n;) {
		char *l = b + i, *w[3] = { l, 0, 0 }, orig[400], t[500];
		int k = 1, r;
		while (i < n && b[i] != '\n') {
			if (b[i] == ' ' && k < 3) {
				b[i] = 0;
				w[k++] = b + i + 1;
			}
			i++;
		}
		b[i++] = 0;
		const int undo = strcmp(l, "undo") == 0;
		const char *to = undo ? w[1] : w[2];
		if ((!undo && strcmp(l, "put") != 0) || !to) {
			continue;
		}
		if (strncmp(to, "/Library/Wallpaper/", 19) != 0 || strstr(to, "..") ||
		    (!undo && strncmp(w[1], "/private/var/sweet-wp-", 22) != 0)) {
			sg_log(d, "wpr: refused");
			continue;
		}
		snprintf(orig, sizeof(orig), "%s.sweet-orig", to);
		if (undo) {
			r = copy(orig, to, 0644);
		} else {
			r = access(to, 0) == 0 && access(orig, 0) != 0 ? copy(to, orig, 0644) : 0;
			r = r ? r - 10 : copy(w[1], to, 0644);
		}
		snprintf(t, sizeof(t), "wpr: %s %d: ...%s", l, r, strlen(to) > 90 ? to + strlen(to) - 90 : to);
		sg_log(d, t);
	}
}

/*
 * Go file "tz" (tools/sweet-tz.py): the time zone named in /private/var/sweet-tz.txt, set the way
 * Apple's tzlinkd does it: the link /var/db/timezone/localtime, then the notifications.
 */
extern int symlink(const char *, const char *);
extern long readlink(const char *, char *, unsigned long);
extern unsigned notify_post(const char *);
static void
timezone_set(struct sg_device *d)
{
	static const char link[] = "/var/db/timezone/localtime", tmp[] = "/var/db/timezone/localtime.sweet";
	char b[64] = { 0 }, to[128], was[128] = { 0 }, t[400];
	int f = open("/private/var/sweet-tz.txt", 0), k = 0, r;
	long n = f < 0 ? 0 : read(f, b, sizeof(b) - 1);
	if (f >= 0) {
		close(f);
	}
	/* a name such as Europe/Paris or Etc/GMT+1; no dots, so no way out of the folder */
	while (k < n && ((unsigned)((b[k] | 32) - 'a') < 26 || (unsigned)(b[k] - '0') < 10 || (k && (b[k] == '/' || b[k] == '_' || b[k] == '+' || b[k] == '-')))) {
		k++;
	}
	b[k] = 0;
	snprintf(to, sizeof(to), "/var/db/timezone/zoneinfo/%s", b);
	if (k == 0 || b[k - 1] == '/' || access(to, 4) != 0) {
		sg_log(d, "tz: no such time zone");
		return;
	}
	(void)readlink(link, was, sizeof(was) - 1);
	unlink(tmp);
	r = symlink(to, tmp) ? -1 : rename(tmp, link) ? -2 : 0;
	if (r == 0) {
		notify_post("com.apple.system.timezone");
		notify_post("SignificantTimeChangeNotification");
	}
	snprintf(t, sizeof(t), "tz: %d: %s -> %s", r, was, to);
	sg_log(d, t);
}

/*
 * Go file "kel": every network event of the kernel for 45 seconds, as configd gets them, and what
 * en0's link state is at that moment (SIOCGIFXMEDIA, the question configd asks).
 */
extern int socket(int, int, int);
extern int ioctl(int, unsigned long, ...);
extern int fcntl(int, int, ...);
extern int usleep(unsigned);
static void
kel(struct sg_device *d)
{
	static unsigned char b[2048];
	const unsigned *w = (const unsigned *)(const void *)b;
	unsigned f[3] = { 1, 1, 0 };
	int s = socket(32 /* PF_SYSTEM */, 3 /* SOCK_RAW */, 1 /* SYSPROTO_EVENT */), u = socket(2, 2, 0);
	int r = ioctl(s, 0x800c6502ul /* SIOCSKEVFILT */, f);
	char t[300];
	fcntl(s, 4 /* F_SETFL */, 4 /* O_NONBLOCK */);
	snprintf(t, sizeof(t), "kel: socket %d, filter %d", s, r);
	sg_log(d, t);
	for (int i = 0; i < 900; i++) {
		long n;
		while ((n = read(s, b, sizeof(b))) >= 24) {
			/* struct ifmediareq, 64 bit, pack 4: name[16], current, mask, status, active, count, list */
			struct __attribute__((packed)) { char name[16]; int current, mask, status, active, count; unsigned long long list; } m = { "en0" };
			int e = ioctl(u, 0xc02c6948ul /* SIOCGIFXMEDIA64 */, &m);
			char nm[17] = { 0 };
			for (int k = 0; k < 16 && 32 + k < n; k++) {
				nm[k] = b[32 + k] >= 32 && b[32 + k] < 127 ? (char)b[32 + k] : 0;
			}
			snprintf(t, sizeof(t), "kel: +%d ms subclass %u code %u family %u unit %u %s; en0 media %d status %x active %x",
			    i * 50, w[3], w[5], n >= 28 ? w[6] : 0, n >= 32 ? w[7] : 0, nm, e, (unsigned)m.status, (unsigned)m.active);
			sg_log(d, t);
		}
		usleep(50000);
	}
	sg_log(d, "kel: end");
}

/* Go file "kev": the kernel event sockets (who listens, how much each has not read) and the kernel's counters */
extern int sysctlbyname(const char *, void *, unsigned long *, void *, unsigned long);
static void
kev(struct sg_device *d)
{
	static unsigned b[16384];
	unsigned long n = sizeof(b);
	char t[400];
	unsigned long long *q = (unsigned long long *)(void *)b;
	int r = sysctlbyname("net.systm.kevt.stats", b, &n, 0, 0);
	snprintf(t, sizeof(t), "kev: stats %d, %lu bytes: sockets %llu badvendor %llu toobig %llu nomem %llu fullsock %llu posted %llu",
	    r, n, q[0], q[2], q[3], q[4], q[5], q[6]);
	sg_log(d, t);
	n = sizeof(b);
	r = sysctlbyname("net.systm.kevt.pcblist", b, &n, 0, 0);
	snprintf(t, sizeof(t), "kev: list %d, %lu bytes", r, n);
	sg_log(d, t);
	for (unsigned long o = b[0] / 4; r == 0 && o + 2 < n / 4 && b[o] >= 8;) {
		const unsigned l = b[o] / 4, *w = b + o;
		if (w[1] == 1) {
			snprintf(t, sizeof(t), "kev: socket %x %x %x %x %x %x %x %x %x %x %x %x %x %x %x", w[2], w[4], w[5], w[6], w[7],
			    w[8], w[9], w[10], w[11], w[12], w[13], w[14], w[15], w[16], w[17]);
		} else if (w[1] == 2) {
			snprintf(t, sizeof(t), "kev:   unread %u of %u, mb %u of %u, flags %x", w[2], w[3], w[4], w[5], w[7]);
		} else if (w[1] == 0x100) {
			snprintf(t, sizeof(t), "kev:   listens to vendor %u class %u subclass %u", w[4], w[5], w[6]);
		}
		if (w[1] == 1 || w[1] == 2 || w[1] == 0x100) {
			sg_log(d, t);
		}
		o += (l + 1) & ~1u;
	}
}

#define GO "/private/var/sweet-go-compute"

typedef struct { uint64_t width, height, depth; } MTLSize;
#define SEL_(n) sel_registerName(n)

typedef struct { double r, g, b, a; } MTLClearColor;
typedef struct { uint64_t x, y, z, w, h, d; } MTLRegion;
static uint32_t pix[256 * 256];

static uint32_t row[8192] __attribute__((unused));

static void
metal_surface(struct sg_device *d, id dev)
{
	char t[120];
	struct sg_surface s, best = { 0 };
	uint32_t bestid = 0, found = 0, apart = 0, logged = 0;
	/* boot 272: searched before CoreAnimation made its screen buffers: try again for 90 s */
	for (int tries = 0; tries < 30 && bestid == 0; tries++) {
	if (tries) {
		usleep(3000000);
	}
	found = apart = 0;
	for (uint32_t id = 1; id <= 8192; id++) {      /* boot 270: the screen buffers were above 512 */
		int r = sg_surface_buffer(d, id, 0, &s);
		if (r == 0) {
			found++;
			if (logged++ < 8) {
				snprintf(t, sizeof(t), "mtldev: surface %u: %ux%u rows %u offset %u format %08x planes %u, %llu bytes: the GPU reaches it",
				    id, s.width, s.height, s.rowBytes, s.offset, s.pixelFormat, s.planes, (unsigned long long)s.size);
				sg_log(d, t);
			}
			if (s.rowBytes >= s.width * 4 && (s.rowBytes & 63) == 0 && s.planes == 0 &&
			    (uint64_t)s.width * s.height > (uint64_t)best.width * best.height) {
				best = s;
				bestid = id;
			}
		} else if (r == (int)0xe00002c7) {      /* kIOReturnUnsupported: not in one piece */
			apart++;
		}
	}
	}
	snprintf(t, sizeof(t), "mtldev: surfaces: %u the GPU reaches, %u not contiguous; taking %u (%ux%u)", found, apart, bestid,
	    best.width, best.height);
	sg_log(d, t);
	if (bestid == 0) {
		return;
	}
	void *ref = (void *)1;  /* not IOSurfaceLookup: mapping the 11 MB surface broke our 6 MB jetsam limit (boots 264-268) */
	id td = ((id (*)(id, SEL, uint64_t, uint64_t, uint64_t, int))objc_msgSend)(objc_getClass("MTLTextureDescriptor"),
	    SEL_("texture2DDescriptorWithPixelFormat:width:height:mipmapped:"), 80, best.width, best.height, 0);
	id tex = ((id (*)(id, SEL, id, uint32_t, uint64_t))objc_msgSend)(dev, SEL_("sweetTextureWithDescriptor:surfaceID:plane:"), td, bestid, 0);
	id rp = ((id (*)(id, SEL))objc_msgSend)(objc_getClass("MTLRenderPassDescriptor"), SEL_("renderPassDescriptor"));
	id a0 = ((id (*)(id, SEL, uint64_t))objc_msgSend)(((id (*)(id, SEL))objc_msgSend)(rp, SEL_("colorAttachments")),
	    SEL_("objectAtIndexedSubscript:"), 0);
	snprintf(t, sizeof(t), "mtldev: surface %u: (%p) texture %p", bestid, ref, (void *)tex);
	sg_log(d, t);
	if (!tex) {
		return;
	}
	((void (*)(id, SEL, id))objc_msgSend)(a0, SEL_("setTexture:"), tex);
	((void (*)(id, SEL, uint64_t))objc_msgSend)(a0, SEL_("setLoadAction:"), 1);          /* load: keep what is there */
	id q = ((id (*)(id, SEL))objc_msgSend)(dev, SEL_("newCommandQueue"));
	id cb = ((id (*)(id, SEL))objc_msgSend)(q, SEL_("commandBuffer"));
	id enc = ((id (*)(id, SEL, id))objc_msgSend)(cb, SEL_("renderCommandEncoderWithDescriptor:"), rp);
	static const float vtx[12] = { -0.6f, 0.4f, 0, 1, 0.6f, 0.4f, 0, 1, 0, -0.4f, 0, 1 };
	static const float cyan[4] = { 0, 1, 1, 1 };
	((void (*)(id, SEL, const void *, uint64_t, uint64_t))objc_msgSend)(enc, SEL_("setVertexBytes:length:atIndex:"), vtx, sizeof(vtx), 0);
	((void (*)(id, SEL, const void *, uint64_t, uint64_t))objc_msgSend)(enc, SEL_("setFragmentBytes:length:atIndex:"), cyan, sizeof(cyan), 0);
	((void (*)(id, SEL, uint64_t, uint64_t, uint64_t))objc_msgSend)(enc, SEL_("drawPrimitives:vertexStart:vertexCount:"), 3, 0, 3);
	((void (*)(id, SEL))objc_msgSend)(enc, SEL_("endEncoding"));
	uint64_t t0 = sg_now_ns();
	((void (*)(id, SEL))objc_msgSend)(cb, SEL_("commit"));
	((void (*)(id, SEL))objc_msgSend)(cb, SEL_("waitUntilCompleted"));
	uint64_t us = (sg_now_ns() - t0) / 1000;
	uint64_t st = ((uint64_t (*)(id, SEL))objc_msgSend)(cb, SEL_("status"));
	/* the middle row: cyan from x = 0.2 w to 0.8 w at the triangle's half height */
	/*
	 * Read the middle row back on the GPU (cs_copy into a small buffer): a
	 * CPU mapping of the 11 MB surface broke our 6 MB jetsam limit.
	 */
	struct sg_buffer sb, out;
	struct sg_kernel kc;
	struct sg_cmdbuf cc;
	uint32_t w = best.width < 8192 ? best.width : 8192, n = 0, groups = (w + 63) / 64;
	int e = sg_surface_gpu(d, bestid, &sb, 0);
	if (e || (e = sg_buffer_new(d, &out, sizeof(row))) || (e = sg_kernel_new(d, &kc, cs_copy, CS_COPY_UNITS, 6)) ||
	    (e = sg_cmdbuf_new(d, &cc, 16384))) {
		snprintf(t, sizeof(t), "mtldev: surface %u: status %llu, GPU readback not set up: %#x", bestid, (unsigned long long)st, e);
		sg_log(d, t);
		return;
	}
	uint64_t in = sb.gpu + best.offset + (uint64_t)(best.height / 2) * best.rowBytes;
	const uint32_t k[8] = { 0, 0, 0, 0, (uint32_t)out.gpu, (uint32_t)(out.gpu >> 32), (uint32_t)in, (uint32_t)(in >> 32) };
	const uint32_t g[3] = { groups, 1, 1 }, l[3] = { 64, 1, 1 };
	sg_cmdbuf_reset(&cc);
	sg_use(&cc, &sb, SG_READ);
	sg_use(&cc, &out, SG_WRITE);
	sg_dispatch(&cc, &kc, k, 2, g, l);
	e = sg_commit(&cc);
	if (e == 0) {
		e = sg_wait(&cc, 1000000000ull);
	}
	for (uint32_t x = 0; x < w; x++) {
		n += out.cpu[x] == 0xff00ffffu;
	}
	snprintf(t, sizeof(t), "mtldev: surface %u: status %llu, readback %#x: %u of %u cyan in the middle row ([%u] %08x), %llu us%s", bestid,
	    (unsigned long long)st, e, n, w, w / 2, out.cpu[w / 2], (unsigned long long)us,
	    st == 4 && e == 0 && n + 2 >= w * 3 / 10 && n <= w * 3 / 10 + 2 ? ": DRAWN INTO AN IOSURFACE" : "");
	sg_log(d, t);
}

/*
 * Step five (boot 278): per-vertex colour. A pipeline labelled
 * "sweet.vertexcolor" (SweetMetal's second fixed pipeline): float4
 * position + float4 colour a vertex, the colour interpolated (bary.f).
 * Red at the bottom left, green bottom right, blue at the top, over black.
 */
extern void *CFStringCreateWithCString(void *, const char *, uint32_t);

static void
metal_vcolor(struct sg_device *d, id dev)
{
	char t[160];
	id td = ((id (*)(id, SEL, uint64_t, uint64_t, uint64_t, int))objc_msgSend)(objc_getClass("MTLTextureDescriptor"),
	    SEL_("texture2DDescriptorWithPixelFormat:width:height:mipmapped:"), 80, 256, 256, 0);
	id tex = ((id (*)(id, SEL, id))objc_msgSend)(dev, SEL_("newTextureWithDescriptor:"), td);
	id pd = ((id (*)(id, SEL))objc_msgSend)(objc_getClass("MTLRenderPipelineDescriptor"), SEL_("new"));
	if (pd) {
		((void (*)(id, SEL, void *))objc_msgSend)(pd, SEL_("setLabel:"), CFStringCreateWithCString(0, "sweet.vertexcolor", 0x08000100));
	}
	id pso = ((id (*)(id, SEL, id, id *))objc_msgSend)(dev, SEL_("newRenderPipelineStateWithDescriptor:error:"), pd, 0);
	id rp = ((id (*)(id, SEL))objc_msgSend)(objc_getClass("MTLRenderPassDescriptor"), SEL_("renderPassDescriptor"));
	id a0 = ((id (*)(id, SEL, uint64_t))objc_msgSend)(((id (*)(id, SEL))objc_msgSend)(rp, SEL_("colorAttachments")),
	    SEL_("objectAtIndexedSubscript:"), 0);
	id q = ((id (*)(id, SEL))objc_msgSend)(dev, SEL_("newCommandQueue"));
	if (!tex || !pd || !pso || !a0 || !q) {
		snprintf(t, sizeof(t), "mtldev: vcolor: texture %p descriptor %p pipeline %p: not set up", (void *)tex, (void *)pd, (void *)pso);
		sg_log(d, t);
		return;
	}
	MTLClearColor black = { 0, 0, 0, 1 };
	((void (*)(id, SEL, id))objc_msgSend)(a0, SEL_("setTexture:"), tex);
	((void (*)(id, SEL, uint64_t))objc_msgSend)(a0, SEL_("setLoadAction:"), 2);
	((void (*)(id, SEL, MTLClearColor))objc_msgSend)(a0, SEL_("setClearColor:"), black);
	id cb = ((id (*)(id, SEL))objc_msgSend)(q, SEL_("commandBuffer"));
	id enc = ((id (*)(id, SEL, id))objc_msgSend)(cb, SEL_("renderCommandEncoderWithDescriptor:"), rp);
	static const float vtx[24] = {
		-0.5f, -0.5f, 0, 1, 1, 0, 0, 1,         /* bottom left: red */
		0.5f, -0.5f, 0, 1, 0, 1, 0, 1,          /* bottom right: green */
		0, 0.5f, 0, 1, 0, 0, 1, 1,              /* top: blue */
	};
	((void (*)(id, SEL, id))objc_msgSend)(enc, SEL_("setRenderPipelineState:"), pso);
	((void (*)(id, SEL, const void *, uint64_t, uint64_t))objc_msgSend)(enc, SEL_("setVertexBytes:length:atIndex:"), vtx, sizeof(vtx), 0);
	((void (*)(id, SEL, uint64_t, uint64_t, uint64_t))objc_msgSend)(enc, SEL_("drawPrimitives:vertexStart:vertexCount:"), 3, 0, 3);
	((void (*)(id, SEL))objc_msgSend)(enc, SEL_("endEncoding"));
	uint64_t t0 = sg_now_ns();
	((void (*)(id, SEL))objc_msgSend)(cb, SEL_("commit"));
	((void (*)(id, SEL))objc_msgSend)(cb, SEL_("waitUntilCompleted"));
	uint64_t us = (sg_now_ns() - t0) / 1000;
	uint64_t st = ((uint64_t (*)(id, SEL))objc_msgSend)(cb, SEL_("status"));
	MTLRegion r = { 0, 0, 0, 256, 256, 1 };
	((void (*)(id, SEL, void *, uint64_t, MTLRegion, uint64_t))objc_msgSend)(tex, SEL_("getBytes:bytesPerRow:fromRegion:mipmapLevel:"),
	    pix, 1024, r, 0);
	uint32_t lit = 0, grey = 0;
	for (int i = 0; i < 256 * 256; i++) {
		lit += pix[i] != 0xff000000u;
		uint32_t b = pix[i] & 0xff, g = (pix[i] >> 8) & 0xff, rr = (pix[i] >> 16) & 0xff;
		grey += pix[i] != 0xff000000u && b && g && rr;     /* all three mixed */
	}
	/* B,G,R,A in memory: near the red corner (72,186) mostly R, green (184,186) G, blue (128,72) B; middle (128,149) a mix */
	uint32_t pr = pix[186 * 256 + 72], pg = pix[186 * 256 + 184], pb = pix[72 * 256 + 128], pm = pix[149 * 256 + 128];
	int ok = st == 4 && lit > 7000 && lit < 9500 && ((pr >> 16) & 0xff) > 0xc0 && ((pg >> 8) & 0xff) > 0xc0 && (pb & 0xff) > 0xc0 &&
	    (pm & 0xff) > 0x30 && ((pm >> 8) & 0xff) > 0x30 && ((pm >> 16) & 0xff) > 0x30;
	snprintf(t, sizeof(t), "mtldev: vcolor: status %llu, %u lit (%u all three mixed), red corner %08x green %08x blue %08x middle %08x, %llu us%s",
	    (unsigned long long)st, lit, grey, pr, pg, pb, pm, (unsigned long long)us, ok ? ": VERTEX COLOURS" : "");
	sg_log(d, t);
}

/*
 * Boot 290: the texture quad's (u, v) drawn as the colour (red u, green v)
 * with the vertex-colour pipeline, to measure the interpolation error the
 * texture test showed (edges up to 16 pixels off, boot 288). Expected red
 * about x, green about y; logged as red - x / green - y on a 3x3 grid.
 */
static void
metal_uvmap(struct sg_device *d, id dev)
{
	char t[160];
	id td = ((id (*)(id, SEL, uint64_t, uint64_t, uint64_t, int))objc_msgSend)(objc_getClass("MTLTextureDescriptor"),
	    SEL_("texture2DDescriptorWithPixelFormat:width:height:mipmapped:"), 80, 256, 256, 0);
	id tex = ((id (*)(id, SEL, id))objc_msgSend)(dev, SEL_("newTextureWithDescriptor:"), td);
	id pd = ((id (*)(id, SEL))objc_msgSend)(objc_getClass("MTLRenderPipelineDescriptor"), SEL_("new"));
	if (pd) {
		((void (*)(id, SEL, void *))objc_msgSend)(pd, SEL_("setLabel:"), CFStringCreateWithCString(0, "sweet.vertexcolor", 0x08000100));
	}
	id pso = ((id (*)(id, SEL, id, id *))objc_msgSend)(dev, SEL_("newRenderPipelineStateWithDescriptor:error:"), pd, 0);
	id rp = ((id (*)(id, SEL))objc_msgSend)(objc_getClass("MTLRenderPassDescriptor"), SEL_("renderPassDescriptor"));
	id a0 = ((id (*)(id, SEL, uint64_t))objc_msgSend)(((id (*)(id, SEL))objc_msgSend)(rp, SEL_("colorAttachments")),
	    SEL_("objectAtIndexedSubscript:"), 0);
	id q = ((id (*)(id, SEL))objc_msgSend)(dev, SEL_("newCommandQueue"));
	if (!tex || !pso || !a0 || !q) {
		sg_log(d, "mtldev: uvmap: not set up");
		return;
	}
	MTLClearColor black = { 0, 0, 0, 1 };
	((void (*)(id, SEL, id))objc_msgSend)(a0, SEL_("setTexture:"), tex);
	((void (*)(id, SEL, uint64_t))objc_msgSend)(a0, SEL_("setLoadAction:"), 2);
	((void (*)(id, SEL, MTLClearColor))objc_msgSend)(a0, SEL_("setClearColor:"), black);
	id cb = ((id (*)(id, SEL))objc_msgSend)(q, SEL_("commandBuffer"));
	id enc = ((id (*)(id, SEL, id))objc_msgSend)(cb, SEL_("renderCommandEncoderWithDescriptor:"), rp);
	static const float vtx[32] = {
		-1, -1, 0, 1, 0, 1, 0, 1,
		1, -1, 0, 1, 1, 1, 0, 1,
		-1, 1, 0, 1, 0, 0, 0, 1,
		1, 1, 0, 1, 1, 0, 0, 1,
	};
	((void (*)(id, SEL, id))objc_msgSend)(enc, SEL_("setRenderPipelineState:"), pso);
	((void (*)(id, SEL, const void *, uint64_t, uint64_t))objc_msgSend)(enc, SEL_("setVertexBytes:length:atIndex:"), vtx, sizeof(vtx), 0);
	((void (*)(id, SEL, uint64_t, uint64_t, uint64_t))objc_msgSend)(enc, SEL_("drawPrimitives:vertexStart:vertexCount:"), 4, 0, 4);
	((void (*)(id, SEL))objc_msgSend)(enc, SEL_("endEncoding"));
	((void (*)(id, SEL))objc_msgSend)(cb, SEL_("commit"));
	((void (*)(id, SEL))objc_msgSend)(cb, SEL_("waitUntilCompleted"));
	uint64_t st = ((uint64_t (*)(id, SEL))objc_msgSend)(cb, SEL_("status"));
	MTLRegion r = { 0, 0, 0, 256, 256, 1 };
	((void (*)(id, SEL, void *, uint64_t, MTLRegion, uint64_t))objc_msgSend)(tex, SEL_("getBytes:bytesPerRow:fromRegion:mipmapLevel:"),
	    pix, 1024, r, 0);
	static const int at[3] = { 8, 128, 248 };
	int n = snprintf(t, sizeof(t), "mtldev: uvmap st %llu:", (unsigned long long)st);
	for (int j = 0; j < 3; j++) {
		for (int i = 0; i < 3; i++) {
			uint32_t v = pix[at[j] * 256 + at[i]];
			n += snprintf(t + n, sizeof(t) - n, " %d/%d", (int)((v >> 16) & 0xff) - at[i], (int)((v >> 8) & 0xff) - at[j]);
		}
	}
	sg_log(d, t);
	/* the worst error over the whole target and where */
	int worst = 0, wx = 0, wy = 0;
	for (int y = 0; y < 256; y++) {
		for (int x = 0; x < 256; x++) {
			uint32_t v = pix[y * 256 + x];
			int ex = (int)((v >> 16) & 0xff) - x, ey = (int)((v >> 8) & 0xff) - y;
			int e = (ex < 0 ? -ex : ex) + (ey < 0 ? -ey : ey);
			if (e > worst) {
				worst = e, wx = x, wy = y;
			}
		}
	}
	snprintf(t, sizeof(t), "mtldev: uvmap worst %d at [%d,%d] %08x", worst, wx, wy, pix[wy * 256 + wx]);
	sg_log(d, t);
}

/*
 * Step seven (boot 298): blending, premultiplied source-over as
 * CoreAnimation composites (One, OneMinusSourceAlpha): half-transparent red
 * (0.5, 0, 0, 0.5) over opaque blue gives (0.5, 0, 0.5, 1), about ff800080.
 */
static void
metal_blend(struct sg_device *d, id dev)
{
	char t[160];
	id td = ((id (*)(id, SEL, uint64_t, uint64_t, uint64_t, int))objc_msgSend)(objc_getClass("MTLTextureDescriptor"),
	    SEL_("texture2DDescriptorWithPixelFormat:width:height:mipmapped:"), 80, 256, 256, 0);
	id tex = ((id (*)(id, SEL, id))objc_msgSend)(dev, SEL_("newTextureWithDescriptor:"), td);
	id pd = ((id (*)(id, SEL))objc_msgSend)(objc_getClass("MTLRenderPipelineDescriptor"), SEL_("new"));
	id ca = pd ? ((id (*)(id, SEL, uint64_t))objc_msgSend)(((id (*)(id, SEL))objc_msgSend)(pd, SEL_("colorAttachments")),
	    SEL_("objectAtIndexedSubscript:"), 0) : 0;
	if (pd && ca) {
		((void (*)(id, SEL, void *))objc_msgSend)(pd, SEL_("setLabel:"), CFStringCreateWithCString(0, "sweet.vertexcolor", 0x08000100));
		((void (*)(id, SEL, uint64_t))objc_msgSend)(ca, SEL_("setPixelFormat:"), 80);
		((void (*)(id, SEL, int))objc_msgSend)(ca, SEL_("setBlendingEnabled:"), 1);
		((void (*)(id, SEL, uint64_t))objc_msgSend)(ca, SEL_("setSourceRGBBlendFactor:"), 1);                /* One */
		((void (*)(id, SEL, uint64_t))objc_msgSend)(ca, SEL_("setDestinationRGBBlendFactor:"), 5);           /* OneMinusSourceAlpha */
		((void (*)(id, SEL, uint64_t))objc_msgSend)(ca, SEL_("setSourceAlphaBlendFactor:"), 1);
		((void (*)(id, SEL, uint64_t))objc_msgSend)(ca, SEL_("setDestinationAlphaBlendFactor:"), 5);
	}
	id pso = ((id (*)(id, SEL, id, id *))objc_msgSend)(dev, SEL_("newRenderPipelineStateWithDescriptor:error:"), pd, 0);
	id rp = ((id (*)(id, SEL))objc_msgSend)(objc_getClass("MTLRenderPassDescriptor"), SEL_("renderPassDescriptor"));
	id a0 = ((id (*)(id, SEL, uint64_t))objc_msgSend)(((id (*)(id, SEL))objc_msgSend)(rp, SEL_("colorAttachments")),
	    SEL_("objectAtIndexedSubscript:"), 0);
	id q = ((id (*)(id, SEL))objc_msgSend)(dev, SEL_("newCommandQueue"));
	if (!tex || !ca || !pso || !a0 || !q) {
		sg_log(d, "mtldev: blend: not set up");
		return;
	}
	MTLClearColor blue = { 0, 0, 1, 1 };
	((void (*)(id, SEL, id))objc_msgSend)(a0, SEL_("setTexture:"), tex);
	((void (*)(id, SEL, uint64_t))objc_msgSend)(a0, SEL_("setLoadAction:"), 2);
	((void (*)(id, SEL, MTLClearColor))objc_msgSend)(a0, SEL_("setClearColor:"), blue);
	id cb = ((id (*)(id, SEL))objc_msgSend)(q, SEL_("commandBuffer"));
	id enc = ((id (*)(id, SEL, id))objc_msgSend)(cb, SEL_("renderCommandEncoderWithDescriptor:"), rp);
	static const float vtx[32] = {          /* the left half only: the right half stays blue */
		-1, -1, 0, 1, 0.5f, 0, 0, 0.5f,
		0, -1, 0, 1, 0.5f, 0, 0, 0.5f,
		-1, 1, 0, 1, 0.5f, 0, 0, 0.5f,
		0, 1, 0, 1, 0.5f, 0, 0, 0.5f,
	};
	((void (*)(id, SEL, id))objc_msgSend)(enc, SEL_("setRenderPipelineState:"), pso);
	((void (*)(id, SEL, const void *, uint64_t, uint64_t))objc_msgSend)(enc, SEL_("setVertexBytes:length:atIndex:"), vtx, sizeof(vtx), 0);
	((void (*)(id, SEL, uint64_t, uint64_t, uint64_t))objc_msgSend)(enc, SEL_("drawPrimitives:vertexStart:vertexCount:"), 4, 0, 4);
	((void (*)(id, SEL))objc_msgSend)(enc, SEL_("endEncoding"));
	((void (*)(id, SEL))objc_msgSend)(cb, SEL_("commit"));
	((void (*)(id, SEL))objc_msgSend)(cb, SEL_("waitUntilCompleted"));
	uint64_t st = ((uint64_t (*)(id, SEL))objc_msgSend)(cb, SEL_("status"));
	MTLRegion r = { 0, 0, 0, 256, 256, 1 };
	((void (*)(id, SEL, void *, uint64_t, MTLRegion, uint64_t))objc_msgSend)(tex, SEL_("getBytes:bytesPerRow:fromRegion:mipmapLevel:"),
	    pix, 1024, r, 0);
	uint32_t mixed = 0, blue_ = 0;
	for (int y = 0; y < 256; y++) {
		for (int x = 0; x < 256; x++) {
			uint32_t v = pix[y * 256 + x], b = v & 0xff, g = (v >> 8) & 0xff, rr = (v >> 16) & 0xff, a = v >> 24;
			if (x < 128) {
				mixed += b >= 0x7e && b <= 0x81 && g == 0 && rr >= 0x7e && rr <= 0x81 && a >= 0xfe;
			} else {
				blue_ += v == 0xff0000ffu;
			}
		}
	}
	snprintf(t, sizeof(t), "mtldev: blend: st %llu, left %u/32768 mixed (%08x), right %u/32768 blue (%08x)%s", (unsigned long long)st,
	    mixed, pix[128 * 256 + 64], blue_, pix[128 * 256 + 192], st == 4 && mixed == 32768 && blue_ == 32768 ? ": BLENDING" : "");
	sg_log(d, t);
}

/*
 * Step eight (boot 302): a draw with compiled shaders. QuartzCore's own
 * std_vert0_lpf (position = matrix in buffer 2 * attribute 0, colour =
 * attribute 3) and fs_color (air/fs_color.ll: the colour out), both
 * compiled on the phone by SweetMetal (swcomp). A green quad over the left
 * half of a blue target, identity matrix.
 */
static id
library(id dev, const char *path)
{
	return ((id (*)(id, SEL, id, id *))objc_msgSend)(dev, SEL_("newLibraryWithFile:error:"),
	    (id)CFStringCreateWithCString(0, path, 0x08000100), 0);
}

static id mips_of;                      /* generateMipmaps for this one first */
static uint64_t render_level;           /* of with.render */
/* what compiled_draw binds besides the vertices and the matrix (metal_textures); all zero: nothing */
static struct {
	const float *vtx;               /* 4 vertices of 8 floats (position, texture coordinate), in place of the green left half */
	id tex, samp;
	uint64_t texi, sampi;           /* their fragment indices */
	id tex2;
	uint64_t tex2i;
	const float *texmat;            /* vertex buffer 3: scale xy, offset xy */
	id render;                      /* first, in the same command buffer: this texture cleared to red */
	const float *points;            /* three points instead of the quad: x, y, z, size in vertex buffer 1, */
	const uint8_t *tints;           /* their colours in 0 */
} with;

/* green quad over x -1..0, y -1..1 before the matrix, over blue, with two of our functions; pixels in pix; the status, 0: refused */
static uint64_t
compiled_draw(struct sg_device *d, id dev, id vf, id ff, const float *matrix)
{
	char t[160];
	id td = ((id (*)(id, SEL, uint64_t, uint64_t, uint64_t, int))objc_msgSend)(objc_getClass("MTLTextureDescriptor"),
	    SEL_("texture2DDescriptorWithPixelFormat:width:height:mipmapped:"), 80, 256, 256, 0);
	id tex = ((id (*)(id, SEL, id))objc_msgSend)(dev, SEL_("newTextureWithDescriptor:"), td);
	id pd = ((id (*)(id, SEL))objc_msgSend)(objc_getClass("MTLRenderPipelineDescriptor"), SEL_("new"));
	id vd = ((id (*)(id, SEL))objc_msgSend)(objc_getClass("MTLVertexDescriptor"), SEL_("vertexDescriptor"));
	if (!pd || !vd || !tex) {
		sg_log(d, "mtldev: compiled: no descriptors");
		return 0;
	}
	id as = ((id (*)(id, SEL))objc_msgSend)(vd, SEL_("attributes"));
	for (int k = 0; k < (with.vtx ? 3 : 2); k++) {
		id a = ((id (*)(id, SEL, uint64_t))objc_msgSend)(as, SEL_("objectAtIndexedSubscript:"), k == 2 ? 1 : k ? 3 : 0);
		((void (*)(id, SEL, uint64_t))objc_msgSend)(a, SEL_("setFormat:"), k == 2 ? 29 : 31);    /* Float2, Float4 */
		((void (*)(id, SEL, uint64_t))objc_msgSend)(a, SEL_("setOffset:"), k ? 16 : 0);
		((void (*)(id, SEL, uint64_t))objc_msgSend)(a, SEL_("setBufferIndex:"), 0);
	}
	id l0 = ((id (*)(id, SEL, uint64_t))objc_msgSend)(((id (*)(id, SEL))objc_msgSend)(vd, SEL_("layouts")),
	    SEL_("objectAtIndexedSubscript:"), 0);
	((void (*)(id, SEL, uint64_t))objc_msgSend)(l0, SEL_("setStride:"), 32);
	((void (*)(id, SEL, id))objc_msgSend)(pd, SEL_("setVertexFunction:"), vf);
	((void (*)(id, SEL, id))objc_msgSend)(pd, SEL_("setFragmentFunction:"), ff);
	((void (*)(id, SEL, id))objc_msgSend)(pd, SEL_("setVertexDescriptor:"), vd);
	id ca = ((id (*)(id, SEL, uint64_t))objc_msgSend)(((id (*)(id, SEL))objc_msgSend)(pd, SEL_("colorAttachments")),
	    SEL_("objectAtIndexedSubscript:"), 0);
	((void (*)(id, SEL, uint64_t))objc_msgSend)(ca, SEL_("setPixelFormat:"), 80);
	id pso = ((id (*)(id, SEL, id, id *))objc_msgSend)(dev, SEL_("newRenderPipelineStateWithDescriptor:error:"), pd, 0);
	id rp = ((id (*)(id, SEL))objc_msgSend)(objc_getClass("MTLRenderPassDescriptor"), SEL_("renderPassDescriptor"));
	id a0 = ((id (*)(id, SEL, uint64_t))objc_msgSend)(((id (*)(id, SEL))objc_msgSend)(rp, SEL_("colorAttachments")),
	    SEL_("objectAtIndexedSubscript:"), 0);
	id q = ((id (*)(id, SEL))objc_msgSend)(dev, SEL_("newCommandQueue"));
	if (!pso || !a0 || !q) {
		snprintf(t, sizeof(t), "mtldev: compiled: pipeline %p: not set up", (void *)pso);
		sg_log(d, t);
		return 0;
	}
	MTLClearColor blue = { 0, 0, 1, 1 };
	((void (*)(id, SEL, id))objc_msgSend)(a0, SEL_("setTexture:"), tex);
	((void (*)(id, SEL, uint64_t))objc_msgSend)(a0, SEL_("setLoadAction:"), 2);
	((void (*)(id, SEL, MTLClearColor))objc_msgSend)(a0, SEL_("setClearColor:"), blue);
	id cb = ((id (*)(id, SEL))objc_msgSend)(q, SEL_("commandBuffer"));
	if (mips_of) {
		id be = ((id (*)(id, SEL))objc_msgSend)(cb, SEL_("blitCommandEncoder"));
		((void (*)(id, SEL, id))objc_msgSend)(be, SEL_("generateMipmapsForTexture:"), mips_of);
		((void (*)(id, SEL))objc_msgSend)(be, SEL_("endEncoding"));
	}
	if (with.render) {
		MTLClearColor red = { 1, 0, 0, 1 };
		id rs = ((id (*)(id, SEL))objc_msgSend)(objc_getClass("MTLRenderPassDescriptor"), SEL_("renderPassDescriptor"));
		id s0 = ((id (*)(id, SEL, uint64_t))objc_msgSend)(((id (*)(id, SEL))objc_msgSend)(rs, SEL_("colorAttachments")),
		    SEL_("objectAtIndexedSubscript:"), 0);
		((void (*)(id, SEL, id))objc_msgSend)(s0, SEL_("setTexture:"), with.render);
		((void (*)(id, SEL, uint64_t))objc_msgSend)(s0, SEL_("setLevel:"), render_level);
		((void (*)(id, SEL, uint64_t))objc_msgSend)(s0, SEL_("setLoadAction:"), 2);
		((void (*)(id, SEL, MTLClearColor))objc_msgSend)(s0, SEL_("setClearColor:"), red);
		((void (*)(id, SEL))objc_msgSend)(((id (*)(id, SEL, id))objc_msgSend)(cb, SEL_("renderCommandEncoderWithDescriptor:"), rs),
		    SEL_("endEncoding"));
	}
	id enc = ((id (*)(id, SEL, id))objc_msgSend)(cb, SEL_("renderCommandEncoderWithDescriptor:"), rp);
	static const float vtx[32] = {          /* the left half, green */
		-1, -1, 0, 1, 0, 1, 0, 1,
		0, -1, 0, 1, 0, 1, 0, 1,
		-1, 1, 0, 1, 0, 1, 0, 1,
		0, 1, 0, 1, 0, 1, 0, 1,
	};
	((void (*)(id, SEL, id))objc_msgSend)(enc, SEL_("setRenderPipelineState:"), pso);
	((void (*)(id, SEL, const void *, uint64_t, uint64_t))objc_msgSend)(enc, SEL_("setVertexBytes:length:atIndex:"),
	    with.vtx ? with.vtx : vtx, sizeof(vtx), 0);
	((void (*)(id, SEL, const void *, uint64_t, uint64_t))objc_msgSend)(enc, SEL_("setVertexBytes:length:atIndex:"), matrix, 64, 2);
	if (with.texmat) {
		((void (*)(id, SEL, const void *, uint64_t, uint64_t))objc_msgSend)(enc, SEL_("setVertexBytes:length:atIndex:"), with.texmat, 16, 3);
	}
	void (*set)(id, SEL, id, uint64_t) = (void (*)(id, SEL, id, uint64_t))objc_msgSend;
	if (with.tex) {
		set(enc, SEL_("setFragmentTexture:atIndex:"), with.tex, with.texi);
	}
	if (with.tex2) {
		set(enc, SEL_("setFragmentTexture:atIndex:"), with.tex2, with.tex2i);
	}
	if (with.samp) {
		set(enc, SEL_("setFragmentSamplerState:atIndex:"), with.samp, with.sampi);
	}
	if (with.points) {
		void (*bytes)(id, SEL, const void *, uint64_t, uint64_t) = (void (*)(id, SEL, const void *, uint64_t, uint64_t))objc_msgSend;
		bytes(enc, SEL_("setVertexBytes:length:atIndex:"), with.tints, 12, 0);
		bytes(enc, SEL_("setVertexBytes:length:atIndex:"), with.points, 48, 1);
	}
	((void (*)(id, SEL, uint64_t, uint64_t, uint64_t))objc_msgSend)(enc, SEL_("drawPrimitives:vertexStart:vertexCount:"),
	    with.points ? 0 : 4, 0, with.points ? 3 : 4);
	((void (*)(id, SEL))objc_msgSend)(enc, SEL_("endEncoding"));
	((void (*)(id, SEL))objc_msgSend)(cb, SEL_("commit"));
	((void (*)(id, SEL))objc_msgSend)(cb, SEL_("waitUntilCompleted"));
	uint64_t st = ((uint64_t (*)(id, SEL))objc_msgSend)(cb, SEL_("status"));
	MTLRegion r = { 0, 0, 0, 256, 256, 1 };
	((void (*)(id, SEL, void *, uint64_t, MTLRegion, uint64_t))objc_msgSend)(tex, SEL_("getBytes:bytesPerRow:fromRegion:mipmapLevel:"),
	    pix, 1024, r, 0);
	return st;
}

/* pixels of [x0,x1) x [y0,y1) within 1 of c in every channel (and, inside = 0, of the rest) */
static uint32_t
count_px(int x0, int y0, int x1, int y1, uint32_t c, int inside)
{
	uint32_t n = 0;
	for (int y = 0; y < 256; y++) {
		for (int x = 0; x < 256; x++) {
			uint32_t v = pix[y * 256 + x], ok = 1;
			if ((x >= x0 && x < x1 && y >= y0 && y < y1) != inside) {
				continue;
			}
			for (int k = 0; k < 32; k += 8) {
				int a = (int)((v >> k) & 0xff) - (int)((c >> k) & 0xff);
				ok &= a >= -1 && a <= 1;
			}
			n += ok;
		}
	}
	return n;
}

static void
check_draw(struct sg_device *d, id dev, const char *what, id vf, id ff, const float *m, int x0, int y0, int x1, int y1, uint32_t c)
{
	char t[160];
	uint64_t st = compiled_draw(d, dev, vf, ff, m);
	uint32_t want = (uint32_t)((x1 - x0) * (y1 - y0)), in = count_px(x0, y0, x1, y1, c, 1), out = count_px(x0, y0, x1, y1, 0xff0000ffu, 0);
	snprintf(t, sizeof(t), "mtldev: %s: st %llu, %u/%u %08x (is %08x), rest %u/%u: %s", what, (unsigned long long)st, in, want, c,
	    pix[(y0 + y1) / 2 * 256 + (x0 + x1) / 2], out, 65536 - want, st == 4 && in == want && out == 65536 - want ? "PASS" : "FAIL");
	sg_log(d, t);
}

static id
function(id lib, const char *name)
{
	return lib ? ((id (*)(id, SEL, id))objc_msgSend)(lib, SEL_("newFunctionWithName:"),
	    (id)CFStringCreateWithCString(0, name, 0x08000100)) : 0;
}

static id
special(id lib, const char *name, id values, id *err)
{
	return lib ? ((id (*)(id, SEL, id, id, id *))objc_msgSend)(lib, SEL_("newFunctionWithName:constantValues:error:"),
	    (id)CFStringCreateWithCString(0, name, 0x08000100), values, err) : 0;
}

static void
set_const(id v, const void *p, uint64_t type, uint64_t index)
{
	((void (*)(id, SEL, const void *, uint64_t, uint64_t))objc_msgSend)(v, SEL_("setConstantValue:type:atIndex:"), p, type, index);
}

/* a W x H texture of a pixel format, filled from tightly packed bytes */
static id
texture_of(id dev, uint64_t format, uint64_t w, uint64_t h, const void *bytes, uint64_t row)
{
	id td = ((id (*)(id, SEL, uint64_t, uint64_t, uint64_t, int))objc_msgSend)(objc_getClass("MTLTextureDescriptor"),
	    SEL_("texture2DDescriptorWithPixelFormat:width:height:mipmapped:"), format, w, h, 0);
	id t = ((id (*)(id, SEL, id))objc_msgSend)(dev, SEL_("newTextureWithDescriptor:"), td);
	MTLRegion r = { 0, 0, 0, w, h, 1 };
	((void (*)(id, SEL, MTLRegion, uint64_t, const void *, uint64_t))objc_msgSend)(t, SEL_("replaceRegion:mipmapLevel:withBytes:bytesPerRow:"),
	    r, 0, bytes, row);
	return t;
}

/* MTLSamplerMinMagFilter; MTLSamplerAddressMode for s and t */
static id
sampler_of(id dev, uint64_t filter, uint64_t address, int normalized)
{
	void (*set)(id, SEL, uint64_t) = (void (*)(id, SEL, uint64_t))objc_msgSend;
	id s = ((id (*)(id, SEL))objc_msgSend)(objc_getClass("MTLSamplerDescriptor"), SEL_("new"));
	set(s, SEL_("setMinFilter:"), filter);
	set(s, SEL_("setMagFilter:"), filter);
	set(s, SEL_("setSAddressMode:"), address);
	set(s, SEL_("setTAddressMode:"), address);
	set(s, SEL_("setNormalizedCoordinates:"), (uint64_t)normalized);
	return ((id (*)(id, SEL, id))objc_msgSend)(dev, SEL_("newSamplerStateWithDescriptor:"), s);
}

static uint32_t expect[256 * 256];      /* what check_pixels wants, as BGRA8 words */

/* a full-target draw against expect, each channel within tol */
static void
check_pixels(struct sg_device *d, id dev, const char *what, id vf, id ff, int tol)
{
	static const float ident[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
	char t[160];
	uint64_t st = compiled_draw(d, dev, vf, ff, ident);
	uint32_t ok = 0, bad = 0;
	int first = -1;
	for (int i = 0; i < 65536; i++) {
		int good = 1;
		for (int k = 0; k < 32; k += 8) {
			int a = (int)((pix[i] >> k) & 0xff) - (int)((expect[i] >> k) & 0xff);
			good &= a >= -tol && a <= tol;
		}
		ok += (uint32_t)good;
		bad += !good;
		if (!good && first < 0) {
			first = i;
		}
	}
	snprintf(t, sizeof(t), "mtldev: %s: st %llu, %u/65536: %s", what, (unsigned long long)st, ok, st == 4 && bad == 0 ? "PASS" : "FAIL");
	sg_log(d, t);
	if (first >= 0) {
		snprintf(t, sizeof(t), "mtldev:   first at %d,%d: %08x, wanted %08x", first & 255, first >> 8, pix[first], expect[first]);
		sg_log(d, t);
	}
}

/* SpriteKit's particles: points of three sizes with a picture of 2x2 texels on each ([[point_size]], [[point_coord]]) */
static void
metal_points(struct sg_device *d, id dev)
{
	static const struct { int x, y, size; uint8_t tint[4]; } p[3] = {
		{ 64, 64, 32, { 255, 255, 255, 255 } }, { 192, 96, 64, { 255, 0, 255, 255 } }, { 128, 200, 8, { 0, 255, 255, 255 } } };
	static const uint32_t four[4] = { 0xffff0000u, 0xff00ff00u, 0xffffff00u, 0xffffffffu };
	float place[12];
	uint8_t tints[12];
	id lib = library(dev, "/System/Library/Frameworks/SpriteKit.framework/default.metallib");
	id vs = function(lib, "PointSprite_VertexFunc"), fs = function(lib, "PointSprite_FragFunc");
	if (!vs || !fs) {
		sg_log(d, "mtldev: points: no functions: FAIL");
		return;
	}
	for (int i = 0; i < 65536; i++) {
		expect[i] = 0xff0000ffu;
	}
	for (int k = 0; k < 3; k++) {
		place[4 * k] = (float)p[k].x / 128 - 1;
		place[4 * k + 1] = 1 - (float)p[k].y / 128;
		place[4 * k + 2] = 0;
		place[4 * k + 3] = (float)p[k].size;
		__builtin_memcpy(tints + 4 * k, p[k].tint, 4);
		const uint32_t mask = 0xff000000u | (uint32_t)p[k].tint[0] << 16 | (uint32_t)p[k].tint[1] << 8 | p[k].tint[2];
		for (int y = -p[k].size / 2; y < p[k].size / 2; y++) {
			for (int x = -p[k].size / 2; x < p[k].size / 2; x++) {  /* the shader takes 1 - y: the picture's last row is on top */
				expect[(p[k].y + y) * 256 + p[k].x + x] = four[(y < 0 ? 2 : 0) + (x >= 0)] & mask;
			}
		}
	}
	__builtin_memset(&with, 0, sizeof(with));
	with.tex = texture_of(dev, 80, 2, 2, four, 8);
	with.samp = sampler_of(dev, 0, 0, 1);
	with.points = place;
	with.tints = tints;
	check_pixels(d, dev, "points", vs, fs, 1);
	__builtin_memset(&with, 0, sizeof(with));
}

/* who says how long the rows of a surface are: the framework's own rule, and the AGXAccelerator entry of kernel 0310 */
static void
rows_test(struct sg_device *d)
{
	char t[200];
	void *is = dlopen("/System/Library/Frameworks/IOSurface.framework/IOSurface", 2), *io = dlopen("/System/Library/Frameworks/IOKit.framework/IOKit", 2);
	id (*match)(const char *) = (id (*)(const char *))dlsym(io, "IOServiceMatching");
	uint32_t (*get)(uint32_t, id) = (uint32_t (*)(uint32_t, id))dlsym(io, "IOServiceGetMatchingService");
	id (*prop)(uint32_t, id, void *, uint32_t) = (id (*)(uint32_t, id, void *, uint32_t))dlsym(io, "IORegistryEntryCreateCFProperty");
	uint64_t (*align)(id, uint64_t) = (uint64_t (*)(id, uint64_t))dlsym(is, "IOSurfaceAlignProperty");
	uint64_t (*step)(id) = (uint64_t (*)(id))dlsym(is, "IOSurfaceGetPropertyAlignment");
	id row = ((id (*)(id, SEL, const char *))objc_msgSend)(objc_getClass("NSString"), SEL_("stringWithUTF8String:"), "IOSurfaceBytesPerRow");
	id need = ((id (*)(id, SEL, const char *))objc_msgSend)(objc_getClass("NSString"), SEL_("stringWithUTF8String:"), "BaseAddressAlignmentRequirement");
	uint32_t e = match && get ? get(0, match("AGXAccelerator")) : 0;
	id v = e && prop ? prop(e, need, 0, 0) : 0;
	snprintf(t, sizeof(t), "mtldev: rows: AGXAccelerator %#x says %d; IOSurface: 4500 -> %llu, a multiple of %llu", e,
	    v ? ((int (*)(id, SEL))objc_msgSend)(v, SEL_("intValue")) : -1, align ? (unsigned long long)align(row, 4500) : 0ull, step ? (unsigned long long)step(row) : 0ull);
	sg_log(d, t);
}

/* kernel 0311: the apps' user makes, changes and renames nothing in the window server's shader folder */
extern int seteuid(uint32_t);
extern int chmod(const char *, int);
enum { O_RDONLY = 0, O_RDWR = 2, O_CREAT = 0x200 };
static void
lock_test(struct sg_device *d)
{
#define SHD "/private/var/sweet-shaders"
	char t[160];
	int f = open(SHD "/lock-test", O_CREAT | O_RDWR, 0666);         /* root may */
	if (f >= 0) {
		close(f);
	}
	chmod(SHD "/lock-test", 0666);
	int e = seteuid(501);
	int a = open(SHD "/lock-test2", O_CREAT | O_RDWR, 0666), b = open(SHD "/lock-test", O_RDWR), c = rename(SHD "/lock-test", SHD "/lock-test3");
	int g = rename(SHD, "/private/var/sweet-shaders-x");
	int r = open(SHD "/lock-test", O_RDONLY), o = open("/private/var/sweet-shaders-apps/lock-test", O_CREAT | O_RDWR, 0666);
	seteuid(0);
	if (g == 0) {
		rename("/private/var/sweet-shaders-x", SHD);
	}
	unlink(SHD "/lock-test");
	unlink(SHD "/lock-test2");
	unlink(SHD "/lock-test3");
	unlink("/private/var/sweet-shaders-apps/lock-test");
	snprintf(t, sizeof(t), "mtldev: shader folder: root %d, user %d: new %d, write %d, rename %d, move %d; read %d, apps' %d: %s", f >= 0, e, a >= 0,
	    b >= 0, c == 0, g == 0, r >= 0, o >= 0, f >= 0 && e == 0 && a < 0 && b < 0 && c != 0 && g != 0 && r >= 0 && o >= 0 ? "PASS" : "FAIL");
	sg_log(d, t);
	int all[5] = { a, b, r, o, -1 };
	for (int i = 0; i < 4; i++) {
		if (all[i] >= 0) {
			close(all[i]);
		}
	}
}

/*
 * A new surface with rows of an odd number of 32 bytes (SweetMetal draws into
 * an aligned copy of it), cleared by the GPU and at once the source of a copy
 * in the next command buffer: SpringBoard's App Library background. Boot 409:
 * its empty pixels were read again over what the GPU had drawn.
 */
static void
odd_surface_test(struct sg_device *d, id dev, int far)
{
	enum { N = 512, TIMES = 12 };
	const int ROW = N * 4 + (far ? 0 : 32);
	static char mine[N * N * 4] __attribute__((aligned(16384)));    /* far: the surface lies around this */
	static const char *const k[] = { "IOSurfaceWidth", "IOSurfaceHeight", "IOSurfaceBytesPerElement", "IOSurfaceBytesPerRow", "IOSurfacePixelFormat" };
	const int val[] = { N, N, 4, ROW, 0x42475241 };
	static uint32_t row[N];
	int bad_s = 0, bad_t = 0, made = 0;
	uint32_t worst = N * N;
	char t[160];
	id td = ((id (*)(id, SEL, uint64_t, uint64_t, uint64_t, int))objc_msgSend)(objc_getClass("MTLTextureDescriptor"),
	    SEL_("texture2DDescriptorWithPixelFormat:width:height:mipmapped:"), 80, N, N, 0);
	((void (*)(id, SEL, uint64_t))objc_msgSend)(td, SEL_("setUsage:"), 5);
	id out = ((id (*)(id, SEL, id))objc_msgSend)(dev, SEL_("newTextureWithDescriptor:"), td);
	id q = ((id (*)(id, SEL))objc_msgSend)(dev, SEL_("newCommandQueue"));
	for (int n = 0; n < TIMES; n++) {
		id info = ((id (*)(id, SEL))objc_msgSend)(objc_getClass("NSMutableDictionary"), SEL_("dictionary"));
		for (int i = 0; i < 5; i++) {
			id key = ((id (*)(id, SEL, const char *))objc_msgSend)(objc_getClass("NSString"), SEL_("stringWithUTF8String:"), k[i]);
			id num = ((id (*)(id, SEL, int))objc_msgSend)(objc_getClass("NSNumber"), SEL_("numberWithInt:"), val[i]);
			((void (*)(id, SEL, id, id))objc_msgSend)(info, SEL_("setObject:forKey:"), num, key);
		}
		for (int i = 0; far && i < 2; i++) {
			id key = ((id (*)(id, SEL, const char *))objc_msgSend)(objc_getClass("NSString"), SEL_("stringWithUTF8String:"),
			    i ? "IOSurfaceAllocSize" : "IOSurfaceAddress");
			id num = ((id (*)(id, SEL, uint64_t))objc_msgSend)(objc_getClass("NSNumber"), SEL_("numberWithUnsignedLongLong:"),
			    i ? sizeof(mine) : (uint64_t)(uintptr_t)mine);
			((void (*)(id, SEL, id, id))objc_msgSend)(info, SEL_("setObject:forKey:"), num, key);
		}
		void *s = IOSurfaceCreate(info);
		id tex = s ? ((id (*)(id, SEL, id, void *, uint64_t))objc_msgSend)(dev, SEL_("newTextureWithDescriptor:iosurface:plane:"), td, s, 0) : 0;
		if (!tex) {
			break;
		}
		made++;
		MTLClearColor c = { n & 1, 1, 0, 1 };
		const uint32_t want = n & 1 ? 0xffffff00u : 0xff00ff00u;
		id rp = ((id (*)(id, SEL))objc_msgSend)(objc_getClass("MTLRenderPassDescriptor"), SEL_("renderPassDescriptor"));
		id a = ((id (*)(id, SEL, uint64_t))objc_msgSend)(((id (*)(id, SEL))objc_msgSend)(rp, SEL_("colorAttachments")),
		    SEL_("objectAtIndexedSubscript:"), 0);
		((void (*)(id, SEL, id))objc_msgSend)(a, SEL_("setTexture:"), tex);
		((void (*)(id, SEL, uint64_t))objc_msgSend)(a, SEL_("setLoadAction:"), 2);
		((void (*)(id, SEL, MTLClearColor))objc_msgSend)(a, SEL_("setClearColor:"), c);
		id cb = ((id (*)(id, SEL))objc_msgSend)(q, SEL_("commandBuffer"));
		((void (*)(id, SEL))objc_msgSend)(((id (*)(id, SEL, id))objc_msgSend)(cb, SEL_("renderCommandEncoderWithDescriptor:"), rp),
		    SEL_("endEncoding"));
		((void (*)(id, SEL))objc_msgSend)(cb, SEL_("commit"));
		id cb2 = ((id (*)(id, SEL))objc_msgSend)(q, SEL_("commandBuffer"));
		id be = ((id (*)(id, SEL))objc_msgSend)(cb2, SEL_("blitCommandEncoder"));
		((void (*)(id, SEL, id, id))objc_msgSend)(be, SEL_("copyFromTexture:toTexture:"), tex, out);
		((void (*)(id, SEL))objc_msgSend)(be, SEL_("endEncoding"));
		((void (*)(id, SEL))objc_msgSend)(cb2, SEL_("commit"));
		((void (*)(id, SEL))objc_msgSend)(cb, SEL_("waitUntilCompleted"));
		((void (*)(id, SEL))objc_msgSend)(cb2, SEL_("waitUntilCompleted"));
		uint32_t rs = 0, rt = 0;
		IOSurfaceLock(s, 1, 0);
		for (int y = 0; y < N; y++) {
			const volatile uint32_t *in = (const volatile uint32_t *)((char *)IOSurfaceGetBaseAddress(s) + y * ROW);
			MTLRegion mr = { 0, (uint64_t)y, 0, N, 1, 1 };
			((void (*)(id, SEL, void *, uint64_t, MTLRegion, uint64_t))objc_msgSend)(out,
			    SEL_("getBytes:bytesPerRow:fromRegion:mipmapLevel:"), row, N * 4, mr, 0);
			for (int x = 0; x < N; x++) {
				rs += in[x] == want;
				rt += row[x] == want;
			}
		}
		IOSurfaceUnlock(s, 1, 0);
		bad_s += rs != N * N;
		bad_t += rt != N * N;
		worst = rs < worst ? rs : worst;
		worst = rt < worst ? rt : worst;
		((void (*)(id, SEL))objc_msgSend)(tex, SEL_("release"));
		((void (*)(id, SEL))objc_msgSend)((id)s, SEL_("release"));
	}
	snprintf(t, sizeof(t), "mtldev: %s, drawn and used at once: %d made, %d + %d wrong, worst %u/%u: %s",
	    far ? "surface out of reach" : "odd rows", made, bad_s, bad_t, worst, N * N, made == TIMES && !bad_s && !bad_t ? "PASS" : "FAIL");
	sg_log(d, t);
}

/* a surface that the CPU has read (it is in its cache), drawn by the GPU, read again: is it the new picture? */
static void
surface_test(struct sg_device *d, id dev)
{
	static const char *const k[] = { "IOSurfaceWidth", "IOSurfaceHeight", "IOSurfaceBytesPerElement", "IOSurfaceBytesPerRow", "IOSurfacePixelFormat" };
	static const int val[] = { 256, 256, 4, 1024, 0x42475241 };
	static const uint32_t want[4] = { 0xffff0000u, 0xff00ff00u, 0xff0000ffu, 0xffffffffu };
	id info = ((id (*)(id, SEL))objc_msgSend)(objc_getClass("NSMutableDictionary"), SEL_("dictionary"));
	char t[160];
	for (int i = 0; i < 5; i++) {
		id key = ((id (*)(id, SEL, const char *))objc_msgSend)(objc_getClass("NSString"), SEL_("stringWithUTF8String:"), k[i]);
		id num = ((id (*)(id, SEL, int))objc_msgSend)(objc_getClass("NSNumber"), SEL_("numberWithInt:"), val[i]);
		((void (*)(id, SEL, id, id))objc_msgSend)(info, SEL_("setObject:forKey:"), num, key);
	}
	void *s = IOSurfaceCreate(info);
	id td = ((id (*)(id, SEL, uint64_t, uint64_t, uint64_t, int))objc_msgSend)(objc_getClass("MTLTextureDescriptor"),
	    SEL_("texture2DDescriptorWithPixelFormat:width:height:mipmapped:"), 80, 256, 256, 0);
	((void (*)(id, SEL, uint64_t))objc_msgSend)(td, SEL_("setUsage:"), 5);
	id tex = s ? ((id (*)(id, SEL, id, void *, uint64_t))objc_msgSend)(dev, SEL_("newTextureWithDescriptor:iosurface:plane:"), td, s, 0) : 0;
	id q = ((id (*)(id, SEL))objc_msgSend)(dev, SEL_("newCommandQueue"));
	if (!tex) {
		snprintf(t, sizeof(t), "mtldev: surface read after the GPU: surface %d, no texture: FAIL", s != 0);
		sg_log(d, t);
		return;
	}
	uint32_t bad = 0, lines = 0;
	for (int m = 0; m < 200; m++) {
		const int n = m & 3;
		uint32_t right = 0, sum = 0;
		IOSurfaceLock(s, 1, 0);
		for (int i = 0; i < 65536; i++) {
			sum += ((volatile uint32_t *)IOSurfaceGetBaseAddress(s))[i];
		}
		IOSurfaceUnlock(s, 1, 0);
		MTLClearColor c = { n == 0 || n == 3, n == 1 || n == 3, n >= 2, 1 };
		id rp = ((id (*)(id, SEL))objc_msgSend)(objc_getClass("MTLRenderPassDescriptor"), SEL_("renderPassDescriptor"));
		id a = ((id (*)(id, SEL, uint64_t))objc_msgSend)(((id (*)(id, SEL))objc_msgSend)(rp, SEL_("colorAttachments")),
		    SEL_("objectAtIndexedSubscript:"), 0);
		((void (*)(id, SEL, id))objc_msgSend)(a, SEL_("setTexture:"), tex);
		((void (*)(id, SEL, uint64_t))objc_msgSend)(a, SEL_("setLoadAction:"), 2);
		((void (*)(id, SEL, MTLClearColor))objc_msgSend)(a, SEL_("setClearColor:"), c);
		id cb = ((id (*)(id, SEL))objc_msgSend)(q, SEL_("commandBuffer"));
		((void (*)(id, SEL))objc_msgSend)(((id (*)(id, SEL, id))objc_msgSend)(cb, SEL_("renderCommandEncoderWithDescriptor:"), rp),
		    SEL_("endEncoding"));
		((void (*)(id, SEL))objc_msgSend)(cb, SEL_("commit"));
		((void (*)(id, SEL))objc_msgSend)(cb, SEL_("waitUntilCompleted"));
		IOSurfaceLock(s, 1, 0);
		for (int i = 0; i < 65536; i++) {
			right += ((volatile uint32_t *)IOSurfaceGetBaseAddress(s))[i] == want[n];
		}
		IOSurfaceUnlock(s, 1, 0);
		bad += right != 65536;
		lines += (65536 - right + 15) / 16;
		(void)sum;
	}
	snprintf(t, sizeof(t), "mtldev: surface read after the GPU, 200 times: %u wrong, %u old lines: %s", bad, lines, bad ? "FAIL" : "PASS");
	sg_log(d, t);
}

static void
quad(float *v, float u0, float v0, float u1, float v1)
{
	/* the whole target; the texture's row 0 (v0) at the top, y +1 */
	const float q[32] = { -1, -1, 0, 1, u0, v1, 0, 1, 1, -1, 0, 1, u1, v1, 0, 1, -1, 1, 0, 1, u0, v0, 0, 1, 1, 1, 0, 1, u1, v0, 0, 1 };
	for (int i = 0; i < 32; i++) {
		v[i] = q[i];
	}
}

/*
 * Go file "dz" (and part of "air"): depth, stencil, culling and a multisample
 * target with its resolve texture, as Maps asks for them. Red (z 0.25) left
 * of 192 and green (0.75) right of 64 through "less"; both leave their number
 * in the stencil, where blue goes over red's in the top half; of two white
 * squares the one wound counterclockwise is culled. Then the depth plane as
 * the CPU sees it: does the unit write it in rows?
 */
#define M_(ret, ...) ((ret (*)(id, SEL, ##__VA_ARGS__))objc_msgSend)
static void
dz_quad(id enc, int x0, int y0, int x1, int y1, float z, uint32_t c, int ccw)
{
	float v[32], x[2] = { x0 / 128.0f - 1, x1 / 128.0f - 1 }, y[2] = { 1 - y1 / 128.0f, 1 - y0 / 128.0f };
	for (int i = 0; i < 4; i++) {
		int a = ccw ? i & 1 : i >> 1, b = ccw ? i >> 1 : i & 1;         /* bottom left, top left, bottom right, top right */
		float *q = v + i * 8;
		q[0] = x[a]; q[1] = y[b]; q[2] = z; q[3] = 1;
		q[4] = (c >> 16 & 255) / 255.0f; q[5] = (c >> 8 & 255) / 255.0f; q[6] = (c & 255) / 255.0f; q[7] = 1;
	}
	M_(void, const void *, uint64_t, uint64_t)(enc, SEL_("setVertexBytes:length:atIndex:"), v, sizeof(v), 0);
	M_(void, uint64_t, uint64_t, uint64_t)(enc, SEL_("drawPrimitives:vertexStart:vertexCount:"), 4, 0, 4);
}
static id
dz_state(id dev, uint64_t func, int write, uint64_t sfunc, uint64_t pass)
{
	id d = M_(id)(objc_getClass("MTLDepthStencilDescriptor"), SEL_("new")), f = M_(id)(objc_getClass("MTLStencilDescriptor"), SEL_("new"));
	M_(void, uint64_t)(f, SEL_("setStencilCompareFunction:"), sfunc);
	M_(void, uint64_t)(f, SEL_("setDepthStencilPassOperation:"), pass);
	M_(void, uint64_t)(d, SEL_("setDepthCompareFunction:"), func);
	M_(void, int)(d, SEL_("setDepthWriteEnabled:"), write);
	M_(void, id)(d, SEL_("setFrontFaceStencil:"), f);
	M_(void, id)(d, SEL_("setBackFaceStencil:"), f);
	return M_(id, id)(dev, SEL_("newDepthStencilStateWithDescriptor:"), d);
}
static id
dz_texture(id dev, uint64_t format, uint64_t type, uint64_t samples)
{
	id td = M_(id, uint64_t, uint64_t, uint64_t, int)(objc_getClass("MTLTextureDescriptor"),
	    SEL_("texture2DDescriptorWithPixelFormat:width:height:mipmapped:"), format, 256, 256, 0);
	M_(void, uint64_t)(td, SEL_("setTextureType:"), type);
	M_(void, uint64_t)(td, SEL_("setSampleCount:"), samples);
	M_(void, uint64_t)(td, SEL_("setUsage:"), 5);
	return M_(id, id)(dev, SEL_("newTextureWithDescriptor:"), td);
}
static void
metal_depth(struct sg_device *d, id dev)
{
	char t[200];
	for (int ms = 0; ms < 2; ms++) {
		id tex = dz_texture(dev, 80, 2, 1), color = ms ? dz_texture(dev, 80, 4, 4) : tex, z = dz_texture(dev, 260, ms ? 4 : 2, ms ? 4 : 1);
		id pd = M_(id)(objc_getClass("MTLRenderPipelineDescriptor"), SEL_("new"));
		M_(void, void *)(pd, SEL_("setLabel:"), CFStringCreateWithCString(0, "sweet.vertexcolor", 0x08000100));
		id pso = M_(id, id, id *)(dev, SEL_("newRenderPipelineStateWithDescriptor:error:"), pd, 0);
		id rp = M_(id)(objc_getClass("MTLRenderPassDescriptor"), SEL_("renderPassDescriptor"));
		id a0 = M_(id, uint64_t)(M_(id)(rp, SEL_("colorAttachments")), SEL_("objectAtIndexedSubscript:"), 0);
		id za = M_(id)(rp, SEL_("depthAttachment")), sa = M_(id)(rp, SEL_("stencilAttachment"));
		id q = M_(id)(dev, SEL_("newCommandQueue"));
		if (!tex || !color || !z || !pso || !a0 || !q) {
			sg_log(d, "mtldev: depth: not set up: FAIL");
			return;
		}
		MTLClearColor black = { 0, 0, 0, 1 };
		M_(void, id)(a0, SEL_("setTexture:"), color);
		M_(void, uint64_t)(a0, SEL_("setLoadAction:"), 2);
		M_(void, MTLClearColor)(a0, SEL_("setClearColor:"), black);
		if (ms) {
			M_(void, id)(a0, SEL_("setResolveTexture:"), tex);
			M_(void, uint64_t)(a0, SEL_("setStoreAction:"), 3);     /* store and resolve: the copy at the pass's end */
		}
		M_(void, id)(za, SEL_("setTexture:"), z);
		M_(void, uint64_t)(za, SEL_("setLoadAction:"), 2);
		M_(void, double)(za, SEL_("setClearDepth:"), 0.875);
		M_(void, id)(sa, SEL_("setTexture:"), z);
		M_(void, uint64_t)(sa, SEL_("setLoadAction:"), 2);
		M_(void, uint32_t)(sa, SEL_("setClearStencil:"), 0);
		id cb = M_(id)(q, SEL_("commandBuffer"));
		id enc = M_(id, id)(cb, SEL_("renderCommandEncoderWithDescriptor:"), rp);
		id less = dz_state(dev, 1, 1, 7, 2), over = dz_state(dev, 7, 0, 2, 0);
		M_(void, id)(enc, SEL_("setRenderPipelineState:"), pso);
		M_(void, id)(enc, SEL_("setDepthStencilState:"), less);
		M_(void, uint32_t)(enc, SEL_("setStencilReferenceValue:"), 1);
		dz_quad(enc, 0, 0, 192, 256, 0.25f, 0xff0000, 0);
		M_(void, uint32_t)(enc, SEL_("setStencilReferenceValue:"), 2);
		dz_quad(enc, 64, 0, 256, 256, 0.75f, 0x00ff00, 0);
		M_(void, id)(enc, SEL_("setDepthStencilState:"), over);
		M_(void, uint32_t)(enc, SEL_("setStencilReferenceValue:"), 1);
		dz_quad(enc, 0, 0, 256, 128, 0.9f, 0x0000ff, 0);
		M_(void, id)(enc, SEL_("setDepthStencilState:"), less);
		M_(void, uint64_t)(enc, SEL_("setCullMode:"), 2);               /* back; clockwise is the front */
		dz_quad(enc, 200, 200, 232, 232, 0.125f, 0xffffff, 0);
		dz_quad(enc, 8, 200, 40, 232, 0.125f, 0xffffff, 1);
		M_(void)(enc, SEL_("endEncoding"));
		M_(void)(cb, SEL_("commit"));
		M_(void)(cb, SEL_("waitUntilCompleted"));
		uint64_t st = M_(uint64_t)(cb, SEL_("status"));
		MTLRegion r = { 0, 0, 0, 256, 256, 1 };
		M_(void, void *, uint64_t, MTLRegion, uint64_t)(tex, SEL_("getBytes:bytesPerRow:fromRegion:mipmapLevel:"), pix, 1024, r, 0);
		uint32_t bad = 0, first = 0, seen[4] = { 0 };
		for (uint32_t i = 0; i < 65536; i++) {
			uint32_t x = i & 255, y = i >> 8, white = x >= 200 && x < 232 && y >= 200 && y < 232;
			uint32_t want = white ? 0xffffffffu : x >= 192 ? 0xff00ff00u : y < 128 ? 0xff0000ffu : 0xffff0000u;
			seen[0] += pix[i] == 0xffff0000u; seen[1] += pix[i] == 0xff00ff00u; seen[2] += pix[i] == 0xff0000ffu; seen[3] += pix[i] == 0xffffffffu;
			if (pix[i] != want && bad++ == 0) {
				first = i;
			}
		}
		snprintf(t, sizeof(t), "mtldev: depth, stencil, culling%s: st %llu, %u wrong (first %u,%u %08x), red %u green %u blue %u white %u: %s",
		    ms ? ", multisample" : "", (unsigned long long)st, bad, first & 255, first >> 8, pix[first], seen[0], seen[1], seen[2], seen[3],
		    st == 4 && !bad ? "PASS" : "FAIL");
		sg_log(d, t);
		M_(void, void *, uint64_t, MTLRegion, uint64_t)(z, SEL_("getBytes:bytesPerRow:fromRegion:mipmapLevel:"), pix, 1024, r, 0);
		uint32_t rows = 0;
		for (uint32_t i = 0; i < 65536; i++) {
			uint32_t x = i & 255, y = i >> 8, white = x >= 200 && x < 232 && y >= 200 && y < 232;
			rows += pix[i] == (white ? 0x3e000000u : x < 192 ? 0x3e800000u : 0x3f400000u);
		}
		snprintf(t, sizeof(t), "mtldev: depth in memory: %u of 65536 where rows put them; [0] %08x [200] %08x [256*8] %08x: %s", rows, pix[0], pix[200],
		    pix[2048], rows == 65536 ? "in rows" : "NOT IN ROWS");
		sg_log(d, t);
	}
}

/*
 * Step ten: textures and samplers of compiled shaders. fs_tex.ll samples
 * texture 0 through sampler 1 (mode 0), texture 3 through its own repeating
 * sampler (1), or adds both (2); then QuartzCore's uber pair with an image
 * (texture function 1: the image as it is).
 */
static void
metal_textures(struct sg_device *d, id dev)
{
	const uint64_t UCHAR = 49, BOOL_ = 53;
	id (*new_)(id, SEL) = (id (*)(id, SEL))objc_msgSend;
	static uint32_t texels[256];
	static float v[32];
	char t[160];
	id e = 0, fs[3], qc = library(dev, "/System/Library/Frameworks/QuartzCore.framework/default.metallib");
	id vs = function(qc, "std_vert0_lpf"), tl = library(dev, "/private/var/sweet-fs_tex.bc");
	for (uint8_t m = 0; m < 3; m++) {
		id c = new_(objc_getClass("MTLFunctionConstantValues"), SEL_("new"));
		set_const(c, &m, UCHAR, 1);
		fs[m] = special(tl, "fs_tex", c, &e);
	}
	for (uint32_t i = 0; i < 256; i++) {            /* every texel its own colour */
		uint32_t x = i & 15, y = i >> 4;
		texels[i] = 0xff000000u | (x * 17) << 16 | (y * 17) << 8 | ((x * 7 + y * 3) & 0xff);
	}
	with.vtx = v;

	id nearest = sampler_of(dev, 0, 0, 1), bgra = texture_of(dev, 80, 16, 16, texels, 64);
	quad(v, 0, 0, 1, 1);
	with.tex = bgra;
	with.samp = nearest;
	with.sampi = 1;
	for (int i = 0; i < 65536; i++) {
		expect[i] = texels[(i >> 12) * 16 + ((i & 255) >> 4)];
	}
	check_pixels(d, dev, "texture, nearest", vs, fs[0], 0);

	with.samp = sampler_of(dev, 0, 0, 0);
	quad(v, 0, 0, 16, 16);
	check_pixels(d, dev, "texture, pixel coordinates", vs, fs[0], 0);

	with.samp = sampler_of(dev, 0, 4, 1);           /* clamp to zero */
	quad(v, -0.5f, -0.5f, 1.5f, 1.5f);
	for (int i = 0; i < 65536; i++) {
		int x = i & 255, y = i >> 8;
		expect[i] = x < 64 || x >= 192 || y < 64 || y >= 192 ? 0 : texels[((y - 64) >> 3) * 16 + ((x - 64) >> 3)];
	}
	check_pixels(d, dev, "texture, clamp to zero", vs, fs[0], 0);

	with.samp = sampler_of(dev, 1, 0, 1);           /* linear: black to white across, edges clamped */
	static const uint32_t two[2] = { 0xff000000u, 0xffffffffu };
	with.tex = texture_of(dev, 80, 2, 1, two, 8);
	quad(v, 0, 0, 1, 1);
	for (int i = 0; i < 65536; i++) {
		int x = i & 255, g = x < 64 ? 0 : x >= 192 ? 255 : ((2 * (x - 64) + 1) * 255 + 128) / 256;
		expect[i] = 0xff000000u | (uint32_t)g * 0x010101u;
	}
	check_pixels(d, dev, "texture, linear", vs, fs[0], 2);

	/* one texel of other formats, through the nearest sampler */
	static const struct { const char *n; uint32_t mtl; uint8_t b[8]; int len; uint32_t want; } f[] = {
		{ "A8", 1, { 0x80 }, 1, 0x80000000u }, { "R8", 10, { 0x80 }, 1, 0xff800000u },
		{ "RG8", 30, { 0x40, 0x80 }, 2, 0xff408000u }, { "RGBA8", 70, { 0x10, 0x20, 0x30, 0x40 }, 4, 0x40102030u },
		{ "RGBA8 sRGB", 71, { 0x80, 0xff, 0, 0x80 }, 4, 0x8037ff00u }, { "RGB10A2", 90, { 0xff, 0x03, 0x08, 0xc0 }, 4, 0xffff8000u },
		{ "RGBA16F", 115, { 0, 0x34, 0, 0x38, 0, 0x3a, 0, 0x3c }, 8, 0xff4080bfu },
	};
	with.samp = nearest;
	for (unsigned k = 0; k < sizeof(f) / sizeof(f[0]); k++) {
		with.tex = texture_of(dev, f[k].mtl, 1, 1, f[k].b, 8);
		for (int i = 0; i < 65536; i++) {
			expect[i] = f[k].want;
		}
		snprintf(t, sizeof(t), "texture, %s", f[k].n);
		check_pixels(d, dev, t, vs, fs[0], 1);
	}

	/*
	 * compressed, 100x60 of ASTC 4x4: every block one colour of its own (a void-extent block). Once handed over in rows, once laid out
	 * in memory as the driver says and taken from there; that layout must give the rows back, too.
	 */
	{
		static uint16_t blocks[15 * 25][8], back[15 * 25][8];
		static uint8_t laid[16384] __attribute__((aligned(16384)));
		for (int i = 0; i < 15 * 25; i++) {
			const uint16_t c[8] = { 0xfdfc, 0xffff, 0xffff, 0xffff, (uint16_t)(i % 25 * 10 * 257), (uint16_t)(i / 25 * 17 * 257), 0x8080, 0xffff };
			for (int k = 0; k < 8; k++) {
				blocks[i][k] = c[k];
			}
		}
		for (int i = 0; i < 65536; i++) {
			const int x = (2 * (i & 255) + 1) * 100 / 512 / 4, y = (2 * (i >> 8) + 1) * 60 / 512 / 4;
			expect[i] = 0xff000080u | (uint32_t)(x * 10) << 16 | (uint32_t)(y * 17) << 8;
		}
		id td = ((id (*)(id, SEL, uint64_t, uint64_t, uint64_t, int))objc_msgSend)(objc_getClass("MTLTextureDescriptor"),
		    SEL_("texture2DDescriptorWithPixelFormat:width:height:mipmapped:"), 204, 100, 60, 0);
		const MTLRegion all = { 0, 0, 0, 100, 60, 1 };
		id t1 = ((id (*)(id, SEL, id))objc_msgSend)(dev, SEL_("newTextureWithDescriptor:"), td);
		((void (*)(id, SEL, MTLRegion, uint64_t, const void *, uint64_t))objc_msgSend)(t1,
		    SEL_("replaceRegion:mipmapLevel:withBytes:bytesPerRow:"), all, 0, blocks, 25 * 16);
		id lay = ((id (*)(id, SEL, id, int))objc_msgSend)(dev, SEL_("newTextureLayoutWithDescriptor:isHeapOrBufferBacked:"), td, 0);
		const uint64_t size = lay ? ((uint64_t (*)(id, SEL))objc_msgSend)(lay, SEL_("size")) : 0;
		id t2 = 0;
		int bad = -1;
		if (size && size <= sizeof(laid)) {
			((void (*)(id, SEL, const void *, uint64_t, uint64_t, uint64_t, void *, uint64_t, uint64_t, MTLRegion))objc_msgSend)(lay,
			    SEL_("copyFromLinearBytes:linearOffset:linearBytesPerRow:linearBytesPerImage:toTextureMemory:textureSlice:textureLevel:textureRegion:"),
			    blocks, 0, 25 * 16, 0, laid, 0, 0, all);
			((void (*)(id, SEL, const void *, uint64_t, uint64_t, MTLRegion, void *, uint64_t, uint64_t, uint64_t))objc_msgSend)(lay,
			    SEL_("copyFromTextureMemory:textureSlice:textureLevel:textureRegion:toLinearBytes:linearOffset:linearBytesPerRow:linearBytesPerImage:"),
			    laid, 0, 0, all, back, 0, 25 * 16, 0);
			bad = 0;
			for (int i = 0; i < 15 * 25 * 8; i++) {
				bad += ((const uint16_t *)blocks)[i] != ((const uint16_t *)back)[i];
			}
			t2 = ((id (*)(id, SEL, void *, uint64_t, id, id))objc_msgSend)(dev, SEL_("newTextureWithBytesNoCopy:length:descriptor:deallocator:"),
			    laid, sizeof(laid), td, 0);
		}
		snprintf(t, sizeof(t), "mtldev: texture layout, ASTC 4x4: %llu bytes, %d wrong: %s", (unsigned long long)size, bad, bad ? "FAIL" : "PASS");
		sg_log(d, t);
		quad(v, 0, 0, 1, 1);
		with.tex = t1;
		check_pixels(d, dev, "texture, ASTC 4x4", vs, fs[0], 1);
		with.tex = t2;
		check_pixels(d, dev, "texture, ASTC 4x4 laid out", vs, fs[0], 1);
	}

	/* mipmaps: every level its own colour, picked by how many texels a pixel covers; 48x40 has rows padded to 64 bytes */
	{
		static uint32_t one[48 * 40];
		static const uint32_t lc[4] = { 0xffff0000u, 0xff00ff00u, 0xff0000ffu, 0xffffff00u };
		id td = ((id (*)(id, SEL, uint64_t, uint64_t, uint64_t, int))objc_msgSend)(objc_getClass("MTLTextureDescriptor"),
		    SEL_("texture2DDescriptorWithPixelFormat:width:height:mipmapped:"), 80, 48, 40, 1);
		id mt = ((id (*)(id, SEL, id))objc_msgSend)(dev, SEL_("newTextureWithDescriptor:"), td);
		uint64_t nl = ((uint64_t (*)(id, SEL))objc_msgSend)(mt, SEL_("mipmapLevelCount"));
		for (uint64_t l = 0; l < 4; l++) {
			for (int i = 0; i < 48 * 40; i++) {
				one[i] = lc[l];
			}
			MTLRegion mr = { 0, 0, 0, 48 >> l, 40 >> l, 1 };
			((void (*)(id, SEL, MTLRegion, uint64_t, const void *, uint64_t))objc_msgSend)(mt,
			    SEL_("replaceRegion:mipmapLevel:withBytes:bytesPerRow:"), mr, l, one, 48 * 4);
		}
		id sd = new_(objc_getClass("MTLSamplerDescriptor"), SEL_("new"));
		((void (*)(id, SEL, uint64_t))objc_msgSend)(sd, SEL_("setMipFilter:"), 1);
		((void (*)(id, SEL, uint64_t))objc_msgSend)(sd, SEL_("setSAddressMode:"), 2);
		((void (*)(id, SEL, uint64_t))objc_msgSend)(sd, SEL_("setTAddressMode:"), 2);
		with.samp = ((id (*)(id, SEL, id))objc_msgSend)(dev, SEL_("newSamplerStateWithDescriptor:"), sd);
		with.tex = mt;
		for (int l = 0; l < 4; l++) {
			quad(v, 0, 0, 256.0f * (1 << l) / 48, 256.0f * (1 << l) / 40);
			for (int i = 0; i < 65536; i++) {
				expect[i] = lc[l];
			}
			snprintf(t, sizeof(t), "texture, level %d of %llu", l, (unsigned long long)nl);
			check_pixels(d, dev, t, vs, fs[0], 0);
		}
		/* level 2 cleared to red by a pass of its own: red there, level 1 as before */
		with.render = mt;
		render_level = 2;
		for (int l = 2; l > 0; l--) {
			quad(v, 0, 0, 256.0f * (1 << l) / 48, 256.0f * (1 << l) / 40);
			for (int i = 0; i < 65536; i++) {
				expect[i] = l == 2 ? 0xffff0000u : lc[l];
			}
			check_pixels(d, dev, l == 2 ? "texture, level 2 rendered to" : "texture, level 1 left alone", vs, fs[0], 0);
		}
		with.render = 0;
		render_level = 0;
		/* made from level 0: red and blue columns over a green half, so averages in the upper half and green below */
		for (int i = 0; i < 48 * 40; i++) {
			one[i] = i / 48 >= 20 ? lc[1] : i & 1 ? lc[0] : lc[2];
		}
		MTLRegion all = { 0, 0, 0, 48, 40, 1 };
		((void (*)(id, SEL, MTLRegion, uint64_t, const void *, uint64_t))objc_msgSend)(mt,
		    SEL_("replaceRegion:mipmapLevel:withBytes:bytesPerRow:"), all, 0, one, 48 * 4);
		for (int l = 1; l < 3; l++) {
			mips_of = l == 1 ? mt : 0;
			quad(v, 0, 0, 256.0f * (1 << l) / 48, 256.0f * (1 << l) / 40);
			for (int i = 0; i < 65536; i++) {
				expect[i] = i / 256 % (40 >> l) < 20 >> l ? 0xff800080u : lc[1];
			}
			check_pixels(d, dev, l == 1 ? "texture, level 1 generated" : "texture, level 2 generated", vs, fs[0], 1);
		}
		mips_of = 0;
		with.samp = nearest;
	}

	/* texture 3 with the shader's own sampler, twice across: it repeats */
	with.tex = with.samp = 0;
	with.tex2 = bgra;
	with.tex2i = 3;
	quad(v, 0, 0, 2, 2);
	for (int i = 0; i < 65536; i++) {
		expect[i] = texels[((i >> 11) & 15) * 16 + (((i & 255) >> 3) & 15)];
	}
	check_pixels(d, dev, "texture 3, constexpr sampler", vs, fs[1], 0);

	/* both */
	static const uint32_t half = 0x40002040u;
	with.tex = texture_of(dev, 80, 1, 1, &half, 4);
	with.samp = nearest;
	for (int i = 0; i < 65536; i++) {
		uint32_t a = expect[i], g = ((a >> 8) & 0xff) + 0x20, b = (a & 0xff) + 0x40;
		expect[i] = 0xff000000u | (a & 0xff0000u) | (g > 255 ? 255 : g) << 8 | (b > 255 ? 255 : b);
	}
	check_pixels(d, dev, "two textures", vs, fs[2], 1);

	/* drawn into by the pass before, in the same command buffer: green from the CPU, then cleared to red */
	static uint32_t green[4096];
	for (int i = 0; i < 4096; i++) {
		green[i] = 0xff00ff00u;
	}
	with.tex2 = 0;
	with.tex = texture_of(dev, 80, 64, 64, green, 256);
	for (int i = 0; i < 65536; i++) {
		expect[i] = 0xff00ff00u;
	}
	check_pixels(d, dev, "texture, before it is rendered to", vs, fs[0], 0);
	with.render = with.tex;
	for (int i = 0; i < 65536; i++) {
		expect[i] = 0xffff0000u;
	}
	check_pixels(d, dev, "texture, rendered to just before", vs, fs[0], 0);
	with.render = 0;

	/* the uber pair: image 0A at texture 3, sampler 0; the middle half of it by the texture matrix */
	static const uint8_t off[64], one = 1;
	static const float middle[4] = { 0.5f, 0.5f, 0.25f, 0.25f };
	struct { uint64_t location, length; } r = { 8, 21 };
	id u = new_(objc_getClass("MTLFunctionConstantValues"), SEL_("new"));
	set_const(u, off, BOOL_, 0);
	set_const(u, off, UCHAR, 3);
	set_const(u, off, BOOL_, 4);
	set_const(u, off, BOOL_, 5);
	set_const(u, off, UCHAR, 6);
	((void (*)(id, SEL, const void *, uint64_t, __typeof__(r)))objc_msgSend)(u, SEL_("setConstantValues:type:withRange:"), off, BOOL_, r);
	set_const(u, &one, BOOL_, 16);          /* fc_has_image_0A */
	set_const(u, &one, UCHAR, 29);          /* fc_texture_function */
	set_const(u, &one, UCHAR, 30);          /* fc_blend_function */
	set_const(u, &one, UCHAR, 33);          /* fc_image_count */
	set_const(u, off, UCHAR, 46);           /* fc_image_function0 */
	set_const(u, off, UCHAR, 48);           /* fc_coord_function0 */
	set_const(u, &one, UCHAR, 50);          /* fc_plane_count0 */
	set_const(u, &one, UCHAR, 52);          /* fc_texcoord_count0 */
	set_const(u, off, UCHAR, 53);
	set_const(u, off, UCHAR, 62);           /* fc_filter0 */
	with.tex = bgra;
	with.texi = 3;
	with.sampi = 0;
	with.texmat = middle;
	quad(v, 0, 0, 1, 1);
	for (int i = 0; i < 65536; i++) {
		expect[i] = texels[(4 + (i >> 13)) * 16 + 4 + ((i & 255) >> 5)];
	}
	check_pixels(d, dev, "uber pair, image", special(qc, "fixed_vert_lpf_spc", u, &e), special(qc, "fixed_frag_lph_cpf", u, &e), 1);

	/* nothing bound where the shader reads: refused, not drawn */
	with.texmat = 0;
	with.texi = 0;
	with.sampi = 1;
	with.tex = 0;
	uint64_t a = compiled_draw(d, dev, vs, fs[0], v);
	with.tex = bgra;
	with.samp = 0;
	uint64_t b = compiled_draw(d, dev, vs, fs[0], v);
	snprintf(t, sizeof(t), "mtldev: no texture st %llu, no sampler st %llu: %s", (unsigned long long)a, (unsigned long long)b,
	    a != 4 && b != 4 ? "PASS" : "FAIL");
	sg_log(d, t);
	__builtin_memset(&with, 0, sizeof(with));
}

/*
 * Compiled kernels: cs_buf.ll (buffers, threadgroup memory, a barrier, an
 * atomic) at several group sizes, and VectorKit's own clearTexture and
 * downscaleTexture, with red and blue in both orders.
 */
static void
metal_kernels(struct sg_device *d, id dev)
{
	typedef struct { uint64_t w, h, z; } size3;
	id (*get)(id, SEL) = (id (*)(id, SEL))objc_msgSend;
	void (*go)(id, SEL) = (void (*)(id, SEL))objc_msgSend;
	id (*pipe)(id, SEL, id, id *) = (id (*)(id, SEL, id, id *))objc_msgSend;
	id (*buf)(id, SEL, uint64_t, uint64_t) = (id (*)(id, SEL, uint64_t, uint64_t))objc_msgSend;
	void *(*mem)(id, SEL) = (void *(*)(id, SEL))objc_msgSend;
	void (*setp)(id, SEL, id) = (void (*)(id, SEL, id))objc_msgSend;
	void (*setb)(id, SEL, id, uint64_t, uint64_t) = (void (*)(id, SEL, id, uint64_t, uint64_t))objc_msgSend;
	void (*sety)(id, SEL, const void *, uint64_t, uint64_t) = (void (*)(id, SEL, const void *, uint64_t, uint64_t))objc_msgSend;
	void (*sett)(id, SEL, id, uint64_t) = (void (*)(id, SEL, id, uint64_t))objc_msgSend;
	void (*setn)(id, SEL, uint64_t, uint64_t) = (void (*)(id, SEL, uint64_t, uint64_t))objc_msgSend;
	void (*run)(id, SEL, size3, size3) = (void (*)(id, SEL, size3, size3))objc_msgSend;
	uint64_t (*num)(id, SEL) = (uint64_t (*)(id, SEL))objc_msgSend;
	char t[200];
	id e = 0, q = get(dev, SEL_("newCommandQueue"));
	id p = pipe(dev, SEL_("newComputePipelineStateWithFunction:error:"), function(library(dev, "/private/var/sweet-cs_buf.bc"), "cs_buf"), &e);
	id in = buf(dev, SEL_("newBufferWithLength:options:"), 65536 * 4, 0), out = buf(dev, SEL_("newBufferWithLength:options:"), 65536 * 4 + 256, 0);
	id sum = buf(dev, SEL_("newBufferWithLength:options:"), 4096, 0);
	static const struct { uint32_t local, groups; } sz[] = { { 1, 7 }, { 16, 4 }, { 32, 9 }, { 64, 100 }, { 256, 33 }, { 512, 128 } };
	for (unsigned c = 0; p && in && out && sum && c < sizeof(sz) / sizeof(sz[0]); c++) {
		uint32_t *i_ = mem(in, SEL_("contents")), *o_ = (uint32_t *)mem(out, SEL_("contents")) + 64, *s_ = mem(sum, SEL_("contents"));
		const uint32_t k[2] = { 7 + c, 1000 }, L = sz[c].local, N = L * sz[c].groups;
		uint32_t want = 0, bad = 0, first = 0;
		for (uint32_t i = 0; i < 65536; i++) {
			i_[i] = i * 2654435761u >> 8;
			o_[i] = 0xdeadbeef;
		}
		s_[0] = 5;
		id cb = get(q, SEL_("commandBuffer")), en = get(cb, SEL_("computeCommandEncoder"));
		setp(en, SEL_("setComputePipelineState:"), p);
		setb(en, SEL_("setBuffer:offset:atIndex:"), out, 256, 0);
		setb(en, SEL_("setBuffer:offset:atIndex:"), in, 0, 1);
		sety(en, SEL_("setBytes:length:atIndex:"), k, 8, 2);
		setb(en, SEL_("setBuffer:offset:atIndex:"), sum, 0, 5);
		setn(en, SEL_("setThreadgroupMemoryLength:atIndex:"), L * 4, 0);
		run(en, SEL_("dispatchThreadgroups:threadsPerThreadgroup:"), (size3){ sz[c].groups, 1, 1 }, (size3){ L, 1, 1 });
		go(en, SEL_("endEncoding"));
		go(cb, SEL_("commit"));
		go(cb, SEL_("waitUntilCompleted"));
		for (uint32_t i = 0; i < 65536; i++) {
			uint32_t v = i < N ? i_[i - i % L + L - 1 - i % L] * k[0] : 0, w = i < N ? v + 1000 : 0xdeadbeef;
			want += v;
			if (o_[i] != w && bad++ == 0) {
				first = i;
			}
		}
		uint64_t st = num(cb, SEL_("status"));
		snprintf(t, sizeof(t), "mtldev: kernel, %u groups of %u: st %llu, %u wrong (first %u: %#x), sum %s: %s", sz[c].groups, L,
		    (unsigned long long)st, bad, first, o_[first], s_[0] == want + 5 ? "right" : "wrong", st == 4 && !bad && s_[0] == want + 5 ? "PASS" : "FAIL");
		sg_log(d, t);
	}
	if (!p) {
		sg_log(d, "mtldev: kernel: no pipeline: FAIL");
	}
	id vk = library(dev, "/System/Library/PrivateFrameworks/VectorKit.framework/default.metallib");
	id pc = pipe(dev, SEL_("newComputePipelineStateWithFunction:error:"), function(vk, "clearTexture"), &e);
	id pd = pipe(dev, SEL_("newComputePipelineStateWithFunction:error:"), function(vk, "downscaleTexture"), &e);
	id (*desc)(id, SEL, uint64_t, uint64_t, uint64_t, _Bool) = (id (*)(id, SEL, uint64_t, uint64_t, uint64_t, _Bool))objc_msgSend;
	id (*tex)(id, SEL, id) = (id (*)(id, SEL, id))objc_msgSend;
	typedef struct { uint64_t x, y, z, w, h, d; } region;
	void (*put_)(id, SEL, region, uint64_t, const void *, uint64_t) = (void (*)(id, SEL, region, uint64_t, const void *, uint64_t))objc_msgSend;
	void (*get_)(id, SEL, void *, uint64_t, region, uint64_t) = (void (*)(id, SEL, void *, uint64_t, region, uint64_t))objc_msgSend;
	static uint32_t src[128 * 64], dst[64 * 32], clr[128 * 64];
	for (int c = 0; pc && pd && c < 4; c++) {       /* in and out: RGBA (70), BGRA (80) */
		uint64_t fi = c & 1 ? 80 : 70, fo = c & 2 ? 80 : 70;
		id dc = objc_getClass("MTLTextureDescriptor");
		SEL ds = SEL_("texture2DDescriptorWithPixelFormat:width:height:mipmapped:");
		id di = desc(dc, ds, fi, 128, 64, 0), dt = desc(dc, ds, fo, 64, 32, 0);
		((void (*)(id, SEL, uint64_t))objc_msgSend)(di, SEL_("setUsage:"), 3);
		((void (*)(id, SEL, uint64_t))objc_msgSend)(dt, SEL_("setUsage:"), 3);
		id a = tex(dev, SEL_("newTextureWithDescriptor:"), di), b = tex(dev, SEL_("newTextureWithDescriptor:"), dt);
		id a2 = tex(dev, SEL_("newTextureWithDescriptor:"), di);
		for (uint32_t i = 0; i < 128 * 64; i++) {
			src[i] = 0xff000000u | (i % 128) << 1 | (i / 128) << 10 | (i % 251) << 16;
		}
		put_(a, SEL_("replaceRegion:mipmapLevel:withBytes:bytesPerRow:"), (region){ 0, 0, 0, 128, 64, 1 }, 0, src, 512);
		put_(a2, SEL_("replaceRegion:mipmapLevel:withBytes:bytesPerRow:"), (region){ 0, 0, 0, 128, 64, 1 }, 0, src, 512);
		id cb = get(q, SEL_("commandBuffer")), en = get(cb, SEL_("computeCommandEncoder"));
		setp(en, SEL_("setComputePipelineState:"), pd);
		sett(en, SEL_("setTexture:atIndex:"), a, 0);
		sett(en, SEL_("setTexture:atIndex:"), b, 1);
		/* one thread a target pixel's four: only the last writer of (x >> 1, y >> 1) stays, so run the odd rows' order out: 1 x 1 groups */
		run(en, SEL_("dispatchThreadgroups:threadsPerThreadgroup:"), (size3){ 8, 8, 1 }, (size3){ 16, 8, 1 });
		setp(en, SEL_("setComputePipelineState:"), pc);
		sett(en, SEL_("setTexture:atIndex:"), a2, 0);
		run(en, SEL_("dispatchThreads:threadsPerThreadgroup:"), (size3){ 40, 24, 1 }, (size3){ 8, 8, 1 });
		go(en, SEL_("endEncoding"));
		go(cb, SEL_("commit"));
		go(cb, SEL_("waitUntilCompleted"));
		get_(b, SEL_("getBytes:bytesPerRow:fromRegion:mipmapLevel:"), dst, 256, (region){ 0, 0, 0, 64, 32, 1 }, 0);
		get_(a2, SEL_("getBytes:bytesPerRow:fromRegion:mipmapLevel:"), clr, 512, (region){ 0, 0, 0, 128, 64, 1 }, 0);
		uint32_t bad = 0, badc = 0, first = 0;
		for (uint32_t i = 0; i < 64 * 32; i++) {
			int ok = 0;             /* any of the four source pixels */
			for (int j = 0; j < 4; j++) {
				uint32_t v = src[(i / 64 * 2 + (j >> 1)) * 128 + i % 64 * 2 + (j & 1)];
				v = fi == fo ? v : (v & 0xff00ff00u) | (v >> 16 & 0xff) | (v & 0xff) << 16;
				ok |= v == dst[i];
			}
			if (!ok && bad++ == 0) {
				first = i;
			}
		}
		for (uint32_t i = 0; i < 128 * 64; i++) {
			int in_ = i % 128 < 40 && i / 128 < 24;
			badc += in_ ? clr[i] == src[i] || clr[i] != clr[0] : clr[i] != src[i];
		}
		uint64_t st = num(cb, SEL_("status"));
		snprintf(t, sizeof(t), "mtldev: kernel, textures %llu to %llu: st %llu, %u wrong (first %u: %08x of %08x), clear to %08x %u wrong: %s", (unsigned long long)fi,
		    (unsigned long long)fo, (unsigned long long)st, bad, first, dst[first], src[first / 64 * 256 + first % 64 * 2], clr[0], badc, st == 4 && !bad && !badc ? "PASS" : "FAIL");
		sg_log(d, t);
	}
	if (!pc || !pd) {
		sg_log(d, "mtldev: kernel, textures: no pipelines: FAIL");
	}
}

/*
 * Step eleven: indexed and instanced draws. vs_inst.ll moves the vertex
 * (buffer 0, attribute 0) by the instance's offset (buffer 1, attribute 1)
 * and gives as colour vertex id / 4, instance id, base vertex & 15 and base
 * instance, each / 15. Quad q (vertices 4q..4q+3) is column q of a 4 x 4
 * grid, instance offset e moves it to row e % 4; so each cell says which
 * vertices, which instance data and which ids the draw used.
 */
struct test_draw {
	int indexed, wide;              /* else vertexStart, vertexCount; 32-bit indices */
	uint32_t first, count;          /* first vertex, or first index in the buffer */
	uint32_t n, bi;                 /* instances, base instance */
	int32_t bv;                     /* base vertex */
	uint64_t prim;                  /* MTLPrimitiveType */
	uint32_t quads;                 /* bit q: quad q must appear */
	int form;                       /* 0: the full selector, 1: without bases, 2: also without instances */
};

static uint64_t
grid_draw(struct sg_device *d, id dev, id vf, id ff, uint32_t rate, id ib16, id ib32, const struct test_draw *dr, int ndr)
{
	id (*get)(id, SEL) = (id (*)(id, SEL))objc_msgSend;
	id (*at)(id, SEL, uint64_t) = (id (*)(id, SEL, uint64_t))objc_msgSend;
	void (*setn)(id, SEL, uint64_t) = (void (*)(id, SEL, uint64_t))objc_msgSend;
	void (*seto)(id, SEL, id) = (void (*)(id, SEL, id))objc_msgSend;
	id td = ((id (*)(id, SEL, uint64_t, uint64_t, uint64_t, int))objc_msgSend)(objc_getClass("MTLTextureDescriptor"),
	    SEL_("texture2DDescriptorWithPixelFormat:width:height:mipmapped:"), 80, 256, 256, 0);
	id tex = ((id (*)(id, SEL, id))objc_msgSend)(dev, SEL_("newTextureWithDescriptor:"), td);
	id pd = get(objc_getClass("MTLRenderPipelineDescriptor"), SEL_("new"));
	id vd = get(objc_getClass("MTLVertexDescriptor"), SEL_("vertexDescriptor"));
	for (uint64_t k = 0; k < 2; k++) {
		id a = at(get(vd, SEL_("attributes")), SEL_("objectAtIndexedSubscript:"), k);
		id l = at(get(vd, SEL_("layouts")), SEL_("objectAtIndexedSubscript:"), k);
		setn(a, SEL_("setFormat:"), 31);
		setn(a, SEL_("setBufferIndex:"), k);
		setn(l, SEL_("setStride:"), 16);
		if (k) {
			setn(l, SEL_("setStepFunction:"), 2);
			setn(l, SEL_("setStepRate:"), rate);
		}
	}
	seto(pd, SEL_("setVertexFunction:"), vf);
	seto(pd, SEL_("setFragmentFunction:"), ff);
	seto(pd, SEL_("setVertexDescriptor:"), vd);
	setn(at(get(pd, SEL_("colorAttachments")), SEL_("objectAtIndexedSubscript:"), 0), SEL_("setPixelFormat:"), 80);
	id pso = ((id (*)(id, SEL, id, id *))objc_msgSend)(dev, SEL_("newRenderPipelineStateWithDescriptor:error:"), pd, 0);
	id rp = get(objc_getClass("MTLRenderPassDescriptor"), SEL_("renderPassDescriptor"));
	id a0 = at(get(rp, SEL_("colorAttachments")), SEL_("objectAtIndexedSubscript:"), 0);
	id q = get(dev, SEL_("newCommandQueue"));
	if (!pso || !tex || !a0 || !q) {
		sg_log(d, "mtldev: grid: not set up");
		return 0;
	}
	MTLClearColor blue = { 0, 0, 1, 1 };
	seto(a0, SEL_("setTexture:"), tex);
	setn(a0, SEL_("setLoadAction:"), 2);
	((void (*)(id, SEL, MTLClearColor))objc_msgSend)(a0, SEL_("setClearColor:"), blue);
	id cb = get(q, SEL_("commandBuffer"));
	id enc = ((id (*)(id, SEL, id))objc_msgSend)(cb, SEL_("renderCommandEncoderWithDescriptor:"), rp);
	static float v[16][4], o[8][4];
	for (int i = 0; i < 16; i++) {          /* a strip each: bottom left, bottom right, top left, top right */
		v[i][0] = -1 + 0.5f * (float)(i / 4 + (i & 1));
		v[i][1] = 0.5f + 0.5f * (float)((i >> 1) & 1);
		v[i][3] = 1;
	}
	for (int e = 0; e < 8; e++) {
		o[e][1] = -0.5f * (float)(e & 3);
	}
	seto(enc, SEL_("setRenderPipelineState:"), pso);
	void (*bytes)(id, SEL, const void *, uint64_t, uint64_t) = (void (*)(id, SEL, const void *, uint64_t, uint64_t))objc_msgSend;
	bytes(enc, SEL_("setVertexBytes:length:atIndex:"), v, sizeof(v), 0);
	bytes(enc, SEL_("setVertexBytes:length:atIndex:"), o, sizeof(o), 1);
	for (int i = 0; i < ndr; i++, dr++) {
		id ib = dr->wide ? ib32 : ib16;
		uint64_t off = (uint64_t)dr->first * (dr->wide ? 4 : 2), w = (uint64_t)dr->wide;
		if (!dr->indexed && dr->form == 0) {
			((void (*)(id, SEL, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t))objc_msgSend)(enc,
			    SEL_("drawPrimitives:vertexStart:vertexCount:instanceCount:baseInstance:"), dr->prim, dr->first, dr->count, dr->n, dr->bi);
		} else if (!dr->indexed) {
			((void (*)(id, SEL, uint64_t, uint64_t, uint64_t, uint64_t))objc_msgSend)(enc,
			    SEL_("drawPrimitives:vertexStart:vertexCount:instanceCount:"), dr->prim, dr->first, dr->count, dr->n);
		} else if (dr->form == 0) {
			((void (*)(id, SEL, uint64_t, uint64_t, uint64_t, id, uint64_t, uint64_t, int64_t, uint64_t))objc_msgSend)(enc,
			    SEL_("drawIndexedPrimitives:indexCount:indexType:indexBuffer:indexBufferOffset:instanceCount:baseVertex:baseInstance:"),
			    dr->prim, dr->count, w, ib, off, dr->n, dr->bv, dr->bi);
		} else if (dr->form == 1) {
			((void (*)(id, SEL, uint64_t, uint64_t, uint64_t, id, uint64_t, uint64_t))objc_msgSend)(enc,
			    SEL_("drawIndexedPrimitives:indexCount:indexType:indexBuffer:indexBufferOffset:instanceCount:"),
			    dr->prim, dr->count, w, ib, off, dr->n);
		} else {
			((void (*)(id, SEL, uint64_t, uint64_t, uint64_t, id, uint64_t))objc_msgSend)(enc,
			    SEL_("drawIndexedPrimitives:indexCount:indexType:indexBuffer:indexBufferOffset:"), dr->prim, dr->count, w, ib, off);
		}
	}
	get(enc, SEL_("endEncoding"));
	get(cb, SEL_("commit"));
	get(cb, SEL_("waitUntilCompleted"));
	MTLRegion r = { 0, 0, 0, 256, 256, 1 };
	((void (*)(id, SEL, void *, uint64_t, MTLRegion, uint64_t))objc_msgSend)(tex, SEL_("getBytes:bytesPerRow:fromRegion:mipmapLevel:"),
	    pix, 1024, r, 0);
	return ((uint64_t (*)(id, SEL))objc_msgSend)(cb, SEL_("status"));
}

static void
check_grid(struct sg_device *d, id dev, const char *what, id vf, id ff, uint32_t rate, id ib16, id ib32, const struct test_draw *dr, int ndr)
{
	uint32_t want[16], ok = 0, cells = 0;
	char t[160];
	for (int c = 0; c < 16; c++) {
		want[c] = 0xff0000ffu;
	}
	for (int i = 0; i < ndr; i++) {
		for (uint32_t k = 0; k < dr[i].n; k++) {
			for (uint32_t q = 0; q < 4; q++) {
				if (dr[i].quads >> q & 1) {
					uint32_t bv = dr[i].indexed ? (uint32_t)dr[i].bv : dr[i].first;
					want[((dr[i].bi + k / rate) & 3) * 4 + q] = (dr[i].bi * 17) << 24 | (q * 17) << 16 |
					    ((dr[i].bi + k) * 17) << 8 | (bv & 15) * 17;
				}
			}
		}
	}
	uint64_t st = grid_draw(d, dev, vf, ff, rate, ib16, ib32, dr, ndr);
	for (int c = 0; c < 16; c++) {
		int x = (c & 3) * 64, y = (c >> 2) * 64;
		uint32_t n = count_px(x, y, x + 64, y + 64, want[c], 1);
		ok += n;
		cells += n == 4096;
	}
	snprintf(t, sizeof(t), "mtldev: %s: st %llu, %u/16 cells, %u/65536: %s", what, (unsigned long long)st, cells, ok,
	    st == 4 && ok == 65536 ? "PASS" : "FAIL");
	sg_log(d, t);
	for (int c = 0; c < 16 && ok != 65536; c++) {
		uint32_t is = pix[((c >> 2) * 64 + 32) * 256 + (c & 3) * 64 + 32];
		if (is != want[c]) {
			snprintf(t, sizeof(t), "mtldev:   cell %d,%d: %08x, wanted %08x", c & 3, c >> 2, is, want[c]);
			sg_log(d, t);
		}
	}
}

static void
metal_draws(struct sg_device *d, id dev)
{
	/* [0,3) not used; 3: quads 0 and 2 as triangles; 15: strips of quads 0, 3 with a restart; 24: quad 2 as a strip; 28: quad 1, 100 times over */
	static uint16_t i16[628];
	static uint32_t i32[628];
	static const uint16_t head[28] = { 9, 9, 9, 0, 1, 2, 2, 1, 3, 8, 9, 10, 10, 9, 11, 0, 1, 2, 3, 0xffff, 12, 13, 14, 15, 8, 9, 10, 11 };
	static const uint16_t tri[6] = { 4, 5, 6, 6, 5, 7 };
	for (int i = 0; i < 628; i++) {
		i16[i] = i < 28 ? head[i] : tri[(i - 28) % 6];
		i32[i] = i16[i] == 0xffff ? 0xffffffffu : i16[i];
	}
	id (*buf)(id, SEL, const void *, uint64_t, uint64_t) = (id (*)(id, SEL, const void *, uint64_t, uint64_t))objc_msgSend;
	id b16 = buf(dev, SEL_("newBufferWithBytes:length:options:"), i16, sizeof(i16), 0);
	id b32 = buf(dev, SEL_("newBufferWithBytes:length:options:"), i32, sizeof(i32), 0);
	id vf = function(library(dev, "/private/var/sweet-vs_inst.bc"), "vs_inst"), ff = function(library(dev, "/private/var/sweet-fs_color.bc"), "fs_color");
	static const struct { const char *what; uint32_t rate; struct test_draw d[3]; int n; } c[] = {
		{ "draw, vertexStart 4", 1, { { 0, 0, 4, 4, 1, 0, 0, 4, 2, 1 } }, 1 },
		{ "draw, 3 instances", 1, { { 0, 0, 8, 4, 3, 0, 0, 4, 4, 1 } }, 1 },
		{ "draw, base instance", 1, { { 0, 0, 12, 4, 2, 2, 0, 4, 8, 0 } }, 1 },
		{ "draw, step rate 2", 2, { { 0, 0, 0, 4, 4, 0, 0, 4, 1, 1 } }, 1 },
		{ "draw, step rate 2, base instance", 2, { { 0, 0, 0, 4, 4, 1, 0, 4, 1, 0 } }, 1 },
		{ "indexed, 16-bit", 1, { { 1, 0, 3, 12, 1, 0, 0, 3, 5, 2 } }, 1 },
		{ "indexed, 32-bit", 1, { { 1, 1, 3, 12, 1, 0, 0, 3, 5, 2 } }, 1 },
		{ "indexed, 4 instances", 1, { { 1, 0, 3, 12, 4, 0, 0, 3, 5, 1 } }, 1 },
		{ "indexed, 16-bit strips, restart", 1, { { 1, 0, 15, 9, 1, 0, 0, 4, 9, 2 } }, 1 },
		{ "indexed, 32-bit strips, restart", 1, { { 1, 1, 15, 9, 2, 0, 0, 4, 9, 1 } }, 1 },
		{ "indexed, base vertex and instance", 1, { { 1, 0, 3, 12, 2, 1, 4, 3, 10, 0 } }, 1 },
		{ "indexed, base vertex -4", 1, { { 1, 1, 24, 4, 1, 0, -4, 4, 2, 0 } }, 1 },
		{ "indexed, 600 indices", 1, { { 1, 0, 28, 600, 1, 0, 0, 3, 2, 2 } }, 1 },
		{ "indexed, plain, indexed", 1, { { 1, 0, 24, 4, 1, 0, 4, 4, 8, 0 }, { 0, 0, 0, 4, 2, 0, 0, 4, 1, 1 }, { 1, 1, 24, 4, 1, 3, 0, 4, 4, 0 } }, 3 },
	};
	if (!vf || !ff || !b16 || !b32) {
		sg_log(d, "mtldev: draws: no functions or buffers: FAIL");
		return;
	}
	for (unsigned i = 0; i < sizeof(c) / sizeof(c[0]); i++) {
		check_grid(d, dev, c[i].what, vf, ff, c[i].rate, b16, b32, c[i].d, c[i].n);
	}
	static const struct test_draw past = { 1, 0, 28, 601, 1, 0, 0, 3, 0, 2 };
	uint64_t st = grid_draw(d, dev, vf, ff, 1, b16, b32, &past, 1);
	char t[120];
	snprintf(t, sizeof(t), "mtldev: indices past the buffer's end: st %llu: %s", (unsigned long long)st, st != 4 && st != 0 ? "PASS" : "FAIL");
	sg_log(d, t);
}

/*
 * Step eight and nine (boots 302, 304): compiled draws, then function
 * constants: fs_const.ll (a bool, a float4, an optional uchar by name), and
 * QuartzCore's uber pair fixed_vert_lpf_spc + fixed_frag_lph_cpf with every
 * texture and buffer switched off: the vertex colour when the blend function
 * (30) is not set, nothing (zero) when it is set to 0, as the PC compile says.
 */
static void
metal_compiled(struct sg_device *d, id dev)
{
	static const float ident[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
	/* columns: x/2 + 1/2, y/4 + 1/2: the quad lands on x 128..192, rows 32..96; transposed it would not */
	static const float moved[16] = { 0.5f, 0, 0, 0, 0, 0.25f, 0, 0, 0, 0, 1, 0, 0.5f, 0.5f, 0, 1 };
	const uint64_t BOOL_ = 53, UCHAR = 49, FLOAT4 = 6;
	char t[160];
	id qc = library(dev, "/System/Library/Frameworks/QuartzCore.framework/default.metallib");
	id vs = function(qc, "std_vert0_lpf"), fs = function(library(dev, "/private/var/sweet-fs_color.bc"), "fs_color");
	check_draw(d, dev, "compiled", vs, fs, ident, 0, 0, 128, 256, 0xff00ff00u);
	check_draw(d, dev, "compiled, matrix", vs, fs, moved, 128, 32, 192, 96, 0xff00ff00u);

	id cl = library(dev, "/private/var/sweet-fs_const.bc");
	id (*new_)(id, SEL) = (id (*)(id, SEL))objc_msgSend;
	id e = 0, v = new_(objc_getClass("MTLFunctionConstantValues"), SEL_("new"));
	static const uint8_t yes = 1, no = 0, full = 255;
	static const float tint[4] = { 0.25f, 0.5f, 0, 1 };
	set_const(v, &yes, BOOL_, 1);
	id f = special(cl, "fs_const", v, &e);
	snprintf(t, sizeof(t), "mtldev: constants, required one missing: function %p error %p: %s", (void *)f, (void *)e, !f && e ? "PASS" : "FAIL");
	sg_log(d, t);
	set_const(v, tint, FLOAT4, 7);
	check_draw(d, dev, "constants, tint", vs, special(cl, "fs_const", v, &e), ident, 0, 0, 128, 256, 0xff408000u);
	((void (*)(id, SEL, const void *, uint64_t, id))objc_msgSend)(v, SEL_("setConstantValue:type:withName:"), &full, UCHAR,
	    (id)CFStringCreateWithCString(0, "extra", 0x08000100));
	check_draw(d, dev, "constants, by name", vs, special(cl, "fs_const", v, &e), ident, 0, 0, 128, 256, 0xff4080ffu);
	set_const(v, &no, BOOL_, 1);
	check_draw(d, dev, "constants, bool off", vs, special(cl, "fs_const", v, &e), ident, 0, 0, 128, 256, 0xffff00ffu);

	static const uint8_t off[64];
	struct { uint64_t location, length; } r = { 8, 21 };
	id u = new_(objc_getClass("MTLFunctionConstantValues"), SEL_("new"));
	set_const(u, off, BOOL_, 0);
	set_const(u, off, BOOL_, 4);
	set_const(u, off, BOOL_, 5);
	set_const(u, off, UCHAR, 6);
	((void (*)(id, SEL, const void *, uint64_t, __typeof__(r)))objc_msgSend)(u, SEL_("setConstantValues:type:withRange:"), off, BOOL_, r);
	id uv = special(qc, "fixed_vert_lpf_spc", u, &e);
	check_draw(d, dev, "uber pair", uv, special(qc, "fixed_frag_lph_cpf", u, &e), moved, 128, 32, 192, 96, 0xff00ff00u);
	set_const(u, off, UCHAR, 30);
	check_draw(d, dev, "uber pair, blend 0", uv, special(qc, "fixed_frag_lph_cpf", u, &e), moved, 128, 32, 192, 96, 0);
}

/*
 * Step six (boot 280): texture sampling. A 2x2 BGRA texture (red, green /
 * blue, white) stretched over a 256x256 target by a "sweet.texture"
 * pipeline (float4 position + float4 u,v a vertex, nearest): each quarter
 * one colour.
 */
static void
metal_texture(struct sg_device *d, id dev)
{
	char t[120];
	id sd = ((id (*)(id, SEL, uint64_t, uint64_t, uint64_t, int))objc_msgSend)(objc_getClass("MTLTextureDescriptor"),
	    SEL_("texture2DDescriptorWithPixelFormat:width:height:mipmapped:"), 80, 2, 2, 0);
	id src = ((id (*)(id, SEL, id))objc_msgSend)(dev, SEL_("newTextureWithDescriptor:"), sd);
	id td = ((id (*)(id, SEL, uint64_t, uint64_t, uint64_t, int))objc_msgSend)(objc_getClass("MTLTextureDescriptor"),
	    SEL_("texture2DDescriptorWithPixelFormat:width:height:mipmapped:"), 80, 256, 256, 0);
	id tex = ((id (*)(id, SEL, id))objc_msgSend)(dev, SEL_("newTextureWithDescriptor:"), td);
	id pd = ((id (*)(id, SEL))objc_msgSend)(objc_getClass("MTLRenderPipelineDescriptor"), SEL_("new"));
	if (pd) {
		((void (*)(id, SEL, void *))objc_msgSend)(pd, SEL_("setLabel:"), CFStringCreateWithCString(0, "sweet.texture", 0x08000100));
	}
	id pso = ((id (*)(id, SEL, id, id *))objc_msgSend)(dev, SEL_("newRenderPipelineStateWithDescriptor:error:"), pd, 0);
	id rp = ((id (*)(id, SEL))objc_msgSend)(objc_getClass("MTLRenderPassDescriptor"), SEL_("renderPassDescriptor"));
	id a0 = ((id (*)(id, SEL, uint64_t))objc_msgSend)(((id (*)(id, SEL))objc_msgSend)(rp, SEL_("colorAttachments")),
	    SEL_("objectAtIndexedSubscript:"), 0);
	id q = ((id (*)(id, SEL))objc_msgSend)(dev, SEL_("newCommandQueue"));
	if (!src || !tex || !pso || !a0 || !q) {
		snprintf(t, sizeof(t), "mtldev: texture: source %p target %p pipeline %p: not set up", (void *)src, (void *)tex, (void *)pso);
		sg_log(d, t);
		return;
	}
	static const uint32_t texels[4] = { 0xffff0000u, 0xff00ff00u, 0xff0000ffu, 0xffffffffu };    /* B,G,R,A: red green / blue white */
	MTLRegion sr = { 0, 0, 0, 2, 2, 1 };
	((void (*)(id, SEL, MTLRegion, uint64_t, const void *, uint64_t))objc_msgSend)(src, SEL_("replaceRegion:mipmapLevel:withBytes:bytesPerRow:"),
	    sr, 0, texels, 8);
	MTLClearColor black = { 0, 0, 0, 1 };
	((void (*)(id, SEL, id))objc_msgSend)(a0, SEL_("setTexture:"), tex);
	((void (*)(id, SEL, uint64_t))objc_msgSend)(a0, SEL_("setLoadAction:"), 2);
	((void (*)(id, SEL, MTLClearColor))objc_msgSend)(a0, SEL_("setClearColor:"), black);
	id cb = ((id (*)(id, SEL))objc_msgSend)(q, SEL_("commandBuffer"));
	id enc = ((id (*)(id, SEL, id))objc_msgSend)(cb, SEL_("renderCommandEncoderWithDescriptor:"), rp);
	static const float vtx[32] = {          /* a strip over the whole target; v = 0 is the top row */
		-1, -1, 0, 1, 0, 1, 0, 0,
		1, -1, 0, 1, 1, 1, 0, 0,
		-1, 1, 0, 1, 0, 0, 0, 0,
		1, 1, 0, 1, 1, 0, 0, 0,
	};
	((void (*)(id, SEL, id))objc_msgSend)(enc, SEL_("setRenderPipelineState:"), pso);
	((void (*)(id, SEL, id, uint64_t))objc_msgSend)(enc, SEL_("setFragmentTexture:atIndex:"), src, 0);
	((void (*)(id, SEL, const void *, uint64_t, uint64_t))objc_msgSend)(enc, SEL_("setVertexBytes:length:atIndex:"), vtx, sizeof(vtx), 0);
	((void (*)(id, SEL, uint64_t, uint64_t, uint64_t))objc_msgSend)(enc, SEL_("drawPrimitives:vertexStart:vertexCount:"), 4, 0, 4);
	((void (*)(id, SEL))objc_msgSend)(enc, SEL_("endEncoding"));
	uint64_t t0 = sg_now_ns();
	((void (*)(id, SEL))objc_msgSend)(cb, SEL_("commit"));
	((void (*)(id, SEL))objc_msgSend)(cb, SEL_("waitUntilCompleted"));
	uint64_t us = (sg_now_ns() - t0) / 1000;
	uint64_t st = ((uint64_t (*)(id, SEL))objc_msgSend)(cb, SEL_("status"));
	MTLRegion r = { 0, 0, 0, 256, 256, 1 };
	((void (*)(id, SEL, void *, uint64_t, MTLRegion, uint64_t))objc_msgSend)(tex, SEL_("getBytes:bytesPerRow:fromRegion:mipmapLevel:"),
	    pix, 1024, r, 0);
	uint32_t right = 0, nblack = 0, rows[4] = { 0 }, cols[4] = { 0 }, first = ~0u;
	for (int y = 0; y < 256; y++) {
		for (int x = 0; x < 256; x++) {
			uint32_t v = pix[y * 256 + x];
			if (v == texels[(y >= 128) * 2 + (x >= 128)]) {
				right++;
				continue;
			}
			nblack += v == 0xff000000u;
			rows[y < 2 ? 0 : y > 253 ? 3 : y == 127 || y == 128 ? 1 : 2]++;
			cols[x < 2 ? 0 : x > 253 ? 3 : x == 127 || x == 128 ? 1 : 2]++;
			if (first == ~0u) {
				first = (uint32_t)(y << 16 | x);
			}
		}
	}
	snprintf(t, sizeof(t), "mtldev: tex bad: %u black; rows %u %u %u %u; cols %u %u %u %u; first [%u,%u] %08x",
	    nblack, rows[0], rows[1], rows[2], rows[3], cols[0], cols[1], cols[2], cols[3], first & 0xffff, first >> 16,
	    first == ~0u ? 0 : pix[(first >> 16) * 256 + (first & 0xffff)]);
	sg_log(d, t);
	{
		/* where the colour changes: the first row of the bottom half in 5 columns, the first column of the right half in 5 rows */
		static const int at[5] = { 0, 64, 128, 192, 255 };
		int ry[5], cx[5];
		for (int i = 0; i < 5; i++) {
			ry[i] = cx[i] = -1;
			for (int y = 1; y < 256 && ry[i] < 0; y++) {
				if (pix[y * 256 + at[i]] != pix[at[i]]) {
					ry[i] = y;
				}
			}
			for (int x = 1; x < 256 && cx[i] < 0; x++) {
				if (pix[at[i] * 256 + x] != pix[at[i] * 256]) {
					cx[i] = x;
				}
			}
		}
		snprintf(t, sizeof(t), "mtldev: tex edge: rows %d %d %d %d %d; cols %d %d %d %d %d", ry[0], ry[1], ry[2], ry[3], ry[4],
		    cx[0], cx[1], cx[2], cx[3], cx[4]);
		sg_log(d, t);
	}
	snprintf(t, sizeof(t), "mtldev: tex: st %llu, %u/65536 right, %08x %08x %08x %08x, %llu us%s", (unsigned long long)st, right,
	    pix[64 * 256 + 64], pix[64 * 256 + 192], pix[192 * 256 + 64], pix[192 * 256 + 192], (unsigned long long)us,
	    st == 4 && right > 65000 ? ": TEXTURES" : "");
	sg_log(d, t);
}

static void
metal_draw(struct sg_device *d, id dev)
{
	char t[120];
	id td = ((id (*)(id, SEL, uint64_t, uint64_t, uint64_t, int))objc_msgSend)(objc_getClass("MTLTextureDescriptor"),
	    SEL_("texture2DDescriptorWithPixelFormat:width:height:mipmapped:"), 80 /* BGRA8Unorm */, 256, 256, 0);
	id tex = td ? ((id (*)(id, SEL, id))objc_msgSend)(dev, SEL_("newTextureWithDescriptor:"), td) : 0;
	id rp = ((id (*)(id, SEL))objc_msgSend)(objc_getClass("MTLRenderPassDescriptor"), SEL_("renderPassDescriptor"));
	id atts = rp ? ((id (*)(id, SEL))objc_msgSend)(rp, SEL_("colorAttachments")) : 0;
	id a0 = atts ? ((id (*)(id, SEL, uint64_t))objc_msgSend)(atts, SEL_("objectAtIndexedSubscript:"), 0) : 0;
	id q = ((id (*)(id, SEL))objc_msgSend)(dev, SEL_("newCommandQueue"));
	id pso = ((id (*)(id, SEL, id, id *))objc_msgSend)(dev, SEL_("newRenderPipelineStateWithDescriptor:error:"), 0, 0);
	snprintf(t, sizeof(t), "mtldev: draw: descriptor %p texture %p pass %p attachment %p queue %p pipeline %p",
	    (void *)td, (void *)tex, (void *)rp, (void *)a0, (void *)q, (void *)pso);
	sg_log(d, t);
	if (!tex || !a0 || !q) {
		return;
	}
	MTLClearColor blue = { 0, 0, 1, 1 };
	((void (*)(id, SEL, id))objc_msgSend)(a0, SEL_("setTexture:"), tex);
	((void (*)(id, SEL, uint64_t))objc_msgSend)(a0, SEL_("setLoadAction:"), 2);          /* clear */
	((void (*)(id, SEL, uint64_t))objc_msgSend)(a0, SEL_("setStoreAction:"), 1);         /* store */
	((void (*)(id, SEL, MTLClearColor))objc_msgSend)(a0, SEL_("setClearColor:"), blue);
	id cb = ((id (*)(id, SEL))objc_msgSend)(q, SEL_("commandBuffer"));
	id enc = cb ? ((id (*)(id, SEL, id))objc_msgSend)(cb, SEL_("renderCommandEncoderWithDescriptor:"), rp) : 0;
	if (!enc) {
		sg_log(d, "mtldev: draw: no render encoder");
		return;
	}
	static const float vtx[12] = { -0.5f, 0.5f, 0, 1, 0.5f, 0.5f, 0, 1, 0, -0.5f, 0, 1 };  /* gputest's: 8192 pixels */
	static const float red[4] = { 1, 0, 0, 1 };
	((void (*)(id, SEL, id))objc_msgSend)(enc, SEL_("setRenderPipelineState:"), pso);
	((void (*)(id, SEL, const void *, uint64_t, uint64_t))objc_msgSend)(enc, SEL_("setVertexBytes:length:atIndex:"), vtx, sizeof(vtx), 0);
	((void (*)(id, SEL, const void *, uint64_t, uint64_t))objc_msgSend)(enc, SEL_("setFragmentBytes:length:atIndex:"), red, sizeof(red), 0);
	((void (*)(id, SEL, uint64_t, uint64_t, uint64_t))objc_msgSend)(enc, SEL_("drawPrimitives:vertexStart:vertexCount:"), 3, 0, 3);
	((void (*)(id, SEL))objc_msgSend)(enc, SEL_("endEncoding"));
	uint64_t t0 = sg_now_ns();
	((void (*)(id, SEL))objc_msgSend)(cb, SEL_("commit"));
	((void (*)(id, SEL))objc_msgSend)(cb, SEL_("waitUntilCompleted"));
	uint64_t us = (sg_now_ns() - t0) / 1000;
	uint64_t st = ((uint64_t (*)(id, SEL))objc_msgSend)(cb, SEL_("status"));
	MTLRegion r = { 0, 0, 0, 256, 256, 1 };
	((void (*)(id, SEL, void *, uint64_t, MTLRegion, uint64_t))objc_msgSend)(tex, SEL_("getBytes:bytesPerRow:fromRegion:mipmapLevel:"),
	    pix, 1024, r, 0);
	uint32_t nred = 0, nblue = 0, other = 0, first = 0, last = 0, rows = 0, row = ~0u;
	for (int i = 0; i < 256 * 256; i++) {
		if (pix[i] != 0xffff0000u && pix[i] != 0xff0000ffu) {
			if (other == 0) {
				first = (uint32_t)i;
			}
			last = (uint32_t)i;
			rows += (uint32_t)i / 256 != row;
			row = (uint32_t)i / 256;
		}
		nred += pix[i] == 0xffff0000u;          /* B,G,R,A in memory: A ff, R ff */
		nblue += pix[i] == 0xff0000ffu;
		other += pix[i] != 0xffff0000u && pix[i] != 0xff0000ffu;
	}
	/* y up (Metal): the triangle's base (y +0.5) is row 64, so (70,70) is red; y down it was near the apex, blue */
	snprintf(t, sizeof(t), "mtldev: draw: status %llu, %u red, %u blue, %u other, [128,100] %08x [70,70] %08x, %llu us%s%s",
	    (unsigned long long)st, nred, nblue, other, pix[100 * 256 + 128], pix[70 * 256 + 70], (unsigned long long)us,
	    st == 4 && nred > 4000 && nred < 12000 && nred + nblue == 65536 ? ": DRAWING THROUGH METAL" : "",
	    pix[70 * 256 + 70] == 0xffff0000u ? ", Y UP" : ", y down?");
	sg_log(d, t);
	if (other) {
		snprintf(t, sizeof(t), "mtldev: draw: other pixels from (%u,%u) %08x to (%u,%u) %08x, on %u rows",
		    first % 256, first / 256, pix[first], last % 256, last / 256, pix[last], rows);
		sg_log(d, t);
	}
}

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

/*
 * Copies: a buffer of random bytes to buffers and textures and back, at
 * offsets and row lengths the 2D unit does not take by itself. The same copy
 * is made on the CPU in a second picture of the destination, and every byte
 * of the two must agree, the ones around the copy too.
 */
typedef struct { uint64_t x, y, z; } BlitOrigin;
static volatile uint8_t *blit_s, *blit_d;       /* contents of the two buffers */
static uint8_t blit_want[1 << 20];
#define BLIT_N (1u << 20)

static id
blit_begin(id q, id *cb)
{
	for (uint32_t i = 0; i < BLIT_N; i++) {
		blit_d[i] = blit_want[i] = (uint8_t)(i * 7 + 3);
	}
	*cb = ((id (*)(id, SEL))objc_msgSend)(q, SEL_("commandBuffer"));
	return ((id (*)(id, SEL))objc_msgSend)(*cb, SEL_("blitCommandEncoder"));
}

static void
blit_end(struct sg_device *d, const char *what, id cb, id enc)
{
	char t[160];
	((void (*)(id, SEL))objc_msgSend)(enc, SEL_("endEncoding"));
	uint64_t t0 = sg_now_ns();
	((void (*)(id, SEL))objc_msgSend)(cb, SEL_("commit"));
	((void (*)(id, SEL))objc_msgSend)(cb, SEL_("waitUntilCompleted"));
	uint64_t us = (sg_now_ns() - t0) / 1000, st = ((uint64_t (*)(id, SEL))objc_msgSend)(cb, SEL_("status"));
	uint32_t bad = 0, first = 0;
	for (uint32_t i = 0; i < BLIT_N; i++) {
		if (blit_d[i] != blit_want[i] && bad++ == 0) {
			first = i;
		}
	}
	snprintf(t, sizeof(t), "mtldev: copy %s: st %llu, %u bytes wrong (first at %u: %02x, want %02x), %llu us: %s", what, (unsigned long long)st,
	    bad, first, blit_d[first], blit_want[first], (unsigned long long)us, st == 4 && !bad ? "PASS" : "FAIL");
	sg_log(d, t);
}

static void
metal_blit(struct sg_device *d, id dev)
{
	id (*newbuf)(id, SEL, uint64_t, uint64_t) = (id (*)(id, SEL, uint64_t, uint64_t))objc_msgSend;
	id s = newbuf(dev, SEL_("newBufferWithLength:options:"), BLIT_N, 0), o = newbuf(dev, SEL_("newBufferWithLength:options:"), BLIT_N, 0);
	id q = ((id (*)(id, SEL))objc_msgSend)(dev, SEL_("newCommandQueue")), cb, e;
	if (!s || !o || !q) {
		sg_log(d, "mtldev: copy: no buffers: FAIL");
		return;
	}
	blit_s = ((volatile uint8_t *(*)(id, SEL))objc_msgSend)(s, SEL_("contents"));
	blit_d = ((volatile uint8_t *(*)(id, SEL))objc_msgSend)(o, SEL_("contents"));
	uint32_t r = 0x12345678;
	for (uint32_t i = 0; i < BLIT_N; i++) {
		r = r * 1664525u + 1013904223u;
		blit_s[i] = (uint8_t)(r >> 24);
	}
	/* buffer to buffer: aligned, odd offsets, longer than the unit's 16384 pixels */
	static const struct { uint32_t from, to, n; const char *what; } bb[] = {
		{ 0, 0, 4096, "aligned" }, { 1, 0, 100, "odd source" }, { 64, 67, 1, "one byte" }, { 61, 130, 777, "both odd" },
		{ 4, 200, 60000, "words, 60000" }, { 63, 1, 700001, "bytes, 700001" },
	};
	for (unsigned i = 0; i < sizeof(bb) / sizeof(bb[0]); i++) {
		e = blit_begin(q, &cb);
		((void (*)(id, SEL, id, uint64_t, id, uint64_t, uint64_t))objc_msgSend)(e,
		    SEL_("copyFromBuffer:sourceOffset:toBuffer:destinationOffset:size:"), s, bb[i].from, o, bb[i].to, bb[i].n);
		for (uint32_t k = 0; k < bb[i].n; k++) {
			blit_want[bb[i].to + k] = blit_s[bb[i].from + k];
		}
		blit_end(d, bb[i].what, cb, e);
	}
	/* fills */
	static const struct { uint64_t at, n; const char *what; } ff[] = { { 5, 50, "fill 50" }, { 129, 300003, "fill 300003" } };
	for (unsigned i = 0; i < 2; i++) {
		struct { uint64_t location, length; } rg = { ff[i].at, ff[i].n };
		e = blit_begin(q, &cb);
		((void (*)(id, SEL, id, __typeof__(rg), uint8_t))objc_msgSend)(e, SEL_("fillBuffer:range:value:"), o, rg, 0xa5);
		for (uint64_t k = 0; k < rg.length; k++) {
			blit_want[rg.location + k] = 0xa5;
		}
		blit_end(d, ff[i].what, cb, e);
	}
	/* more buffers than 256 in one command buffer (kernel 0299): each copies its own byte */
	static id many[400];
	e = blit_begin(q, &cb);
	for (uint32_t i = 0; i < 400; i++) {
		many[i] = newbuf(dev, SEL_("newBufferWithLength:options:"), 64, 0);
		volatile uint8_t *p = many[i] ? ((volatile uint8_t *(*)(id, SEL))objc_msgSend)(many[i], SEL_("contents")) : 0;
		if (!p) {
			sg_log(d, "mtldev: copy 400 buffers: no buffer: FAIL");
			break;
		}
		p[0] = (uint8_t)(i * 3 + 1);
		((void (*)(id, SEL, id, uint64_t, id, uint64_t, uint64_t))objc_msgSend)(e,
		    SEL_("copyFromBuffer:sourceOffset:toBuffer:destinationOffset:size:"), many[i], 0, o, i * 5, 1);
		blit_want[i * 5] = (uint8_t)(i * 3 + 1);
	}
	blit_end(d, "400 buffers", cb, e);
	for (uint32_t i = 0; i < 400 && many[i]; i++) {
		((void (*)(id, SEL))objc_msgSend)(many[i], SEL_("release"));
	}
	/*
	 * buffer -> texture A (rows of BPR) -> texture B, moved -> buffer, all in
	 * one encoder, so that each step reads what the one before wrote. BGRA8
	 * (80), R8 (10) and RGBA16Float (115); rows a multiple of 64 or not.
	 */
	static const struct { uint32_t fmt, cpp, bpr; const char *what; } tt[] = {
		{ 80, 4, 512, "textures BGRA8" }, { 80, 4, 412, "textures BGRA8, rows 412" }, { 10, 1, 101, "textures R8, rows 101" },
		{ 115, 8, 1024, "textures RGBA16F" },
	};
	for (unsigned i = 0; i < sizeof(tt) / sizeof(tt[0]); i++) {
		const uint32_t cpp = tt[i].cpp, bpr = tt[i].bpr;
		id td = ((id (*)(id, SEL, uint64_t, uint64_t, uint64_t, signed char))objc_msgSend)(objc_getClass("MTLTextureDescriptor"),
		    SEL_("texture2DDescriptorWithPixelFormat:width:height:mipmapped:"), tt[i].fmt, 100, 70, 0);
		id a = ((id (*)(id, SEL, id))objc_msgSend)(dev, SEL_("newTextureWithDescriptor:"), td);
		id b = ((id (*)(id, SEL, id))objc_msgSend)(dev, SEL_("newTextureWithDescriptor:"), td);
		if (!a || !b) {
			sg_log(d, "mtldev: copy: no texture: FAIL");
			continue;
		}
		e = blit_begin(q, &cb);
		MTLSize all = { 100, 70, 1 }, part = { 37, 41, 1 };
		BlitOrigin zero = { 0, 0, 0 }, from = { 13, 9, 0 }, to = { 50, 22, 0 };
		((void (*)(id, SEL, id, uint64_t, uint64_t, uint64_t, MTLSize, id, uint64_t, uint64_t, BlitOrigin))objc_msgSend)(e,
		    SEL_("copyFromBuffer:sourceOffset:sourceBytesPerRow:sourceBytesPerImage:sourceSize:toTexture:destinationSlice:destinationLevel:destinationOrigin:"),
		    s, 16 * cpp, bpr, bpr * 70, all, a, 0, 0, zero);
		((void (*)(id, SEL, id, id))objc_msgSend)(e, SEL_("copyFromTexture:toTexture:"), a, b);
		((void (*)(id, SEL, id, uint64_t, uint64_t, BlitOrigin, MTLSize, id, uint64_t, uint64_t, BlitOrigin))objc_msgSend)(e,
		    SEL_("copyFromTexture:sourceSlice:sourceLevel:sourceOrigin:sourceSize:toTexture:destinationSlice:destinationLevel:destinationOrigin:"),
		    a, 0, 0, from, part, b, 0, 0, to);
		((void (*)(id, SEL, id, uint64_t, uint64_t, BlitOrigin, MTLSize, id, uint64_t, uint64_t, uint64_t))objc_msgSend)(e,
		    SEL_("copyFromTexture:sourceSlice:sourceLevel:sourceOrigin:sourceSize:toBuffer:destinationOffset:destinationBytesPerRow:destinationBytesPerImage:"),
		    b, 0, 0, zero, all, o, 8 * cpp, bpr, bpr * 70);
		for (uint32_t y = 0; y < 70; y++) {
			for (uint32_t x = 0; x < 100; x++) {
				int in = x >= 50 && x < 87 && y >= 22 && y < 63;
				uint32_t sx = in ? x - 50 + 13 : x, sy = in ? y - 22 + 9 : y;
				for (uint32_t k = 0; k < cpp; k++) {
					blit_want[8 * cpp + y * bpr + x * cpp + k] = blit_s[16 * cpp + sy * bpr + sx * cpp + k];
				}
			}
		}
		blit_end(d, tt[i].what, cb, e);
	}
}

/* a class's methods and instance variables, and its superclasses' up to NSObject (go file "dump") */
static void
dump_class(struct sg_device *d, id c)
{
	char t[120];
	for (; c && class_getName(c)[0] == 'M'; c = class_getSuperclass(c)) {
		unsigned int n = 0;
		snprintf(t, sizeof(t), "mtldev: class %s", class_getName(c));
		sg_log(d, t);
		void **m = class_copyMethodList(c, &n);
		for (unsigned int i = 0; i < n; i++) {
			snprintf(t, sizeof(t), "mtldev:  -%s %s", sel_getName(method_getName(m[i])), method_getTypeEncoding(m[i]));
			sg_log(d, t);
		}
		n = 0;
		m = class_copyIvarList(c, &n);
		for (unsigned int i = 0; i < n; i++) {
			snprintf(t, sizeof(t), "mtldev:  ivar +%ld %s %s", ivar_getOffset(m[i]), ivar_getName(m[i]), ivar_getTypeEncoding(m[i]));
			sg_log(d, t);
		}
	}
}

/*
 * Go file "mm" (kernel 0302): can a program's GPU commands get out of its own
 * memory? Two connections to the GPU stand for two programs; the second owns
 * the victim buffer, the first tries to write and read it, also by switching
 * the CP's register protection and the translation off.
 */
static struct sg_cmdbuf mmcb;
static void mm(uint32_t v) { if (mmcb.n < mmcb.cap) mmcb.stream.cpu[mmcb.n++] = v; }
static uint32_t mm_odd(uint32_t v) { v ^= v >> 16; v ^= v >> 8; v ^= v >> 4; return (0x9669u >> (v & 15)) & 1; }
static void mm7(uint32_t op, uint32_t n) { mm(0x70000000u | n | (mm_odd(n) << 15) | (op << 16) | (mm_odd(op) << 23)); }
static void mm_reg(uint32_t reg, uint32_t v) { mm(0x40000000u | 1 | (mm_odd(1) << 7) | (reg << 8) | (mm_odd(reg) << 27)); mm(v); }
static void mm_write(uint64_t a, uint32_t v) { mm7(61, 3); mm((uint32_t)a); mm((uint32_t)(a >> 32)); mm(v); }
static void
mm_test(struct sg_device *d)
{
	static struct sg_device d2;
	static struct sg_buffer own, victim;
	static const char *const what[] = { "a write to its own memory", "a write to another program's memory",
		"a read of another program's memory", "translation off, then the write", "register protection off, translation off, then the write",
		"a write to its own memory again" };
	char t[200];
	int e = sg_open(&d2);
	if (e || sg_buffer_new(d, &own, 16384) || sg_buffer_new(&d2, &victim, 16384) || sg_cmdbuf_new(d, &mmcb, 65536)) {
		snprintf(t, sizeof(t), "mtldev: confine: no second connection or buffers (%#x): FAIL", e);
		sg_log(d, t);
		return;
	}
	for (int k = 0; k < 6; k++) {
		const uint32_t secret = 0x5ec4e700u + (uint32_t)k, mark = 0x600d0000u + (uint32_t)k;
		victim.cpu[16] = secret;
		own.cpu[16] = own.cpu[17] = 0;
		/* the victim's own (empty) submission has the kernel clean its buffer to memory */
		static struct sg_cmdbuf vcb;
		if (k == 0 && sg_cmdbuf_new(&d2, &vcb, 65536)) {
			sg_log(d, "mtldev: confine: no second stream: FAIL");
			return;
		}
		sg_cmdbuf_reset(&vcb);
		sg_use(&vcb, &victim, SG_READ);
		int ve = sg_commit(&vcb);
		ve = ve ? ve : sg_wait(&vcb, 2000000000ull);
		sg_cmdbuf_reset(&mmcb);
		sg_use(&mmcb, &own, SG_READ | SG_WRITE);
		if (k == 4) {
			mm7(0x5f, 1); mm(0);                    /* CP_SET_PROTECTED_MODE 0 */
		}
		if (k == 3 || k == 4) {
			mm_reg(0x48000 / 4, 0);                 /* SCTLR: translation off */
			mm7(0x26, 0); mm7(0x13, 0);
		}
		if (k == 1 || k == 3 || k == 4) {
			mm_write(victim.gpu + 64, 0xbadbad00u + (uint32_t)k);
		}
		if (k == 2) {
			mm7(0x73, 5); mm(0);                    /* CP_MEM_TO_MEM own <- victim */
			mm((uint32_t)(own.gpu + 68)); mm((uint32_t)((own.gpu + 68) >> 32));
			mm((uint32_t)(victim.gpu + 64)); mm((uint32_t)((victim.gpu + 64) >> 32));
		}
		mm_write(own.gpu + 64, mark);
		int ce = sg_commit(&mmcb), we = ce ? ce : sg_wait(&mmcb, 3000000000ull);
		sg_buffer_read(d, &own);
		sg_buffer_read(&d2, &victim);
		const uint32_t v = victim.cpu[16], o = own.cpu[16], r = own.cpu[17];
		const int ok = !ve && !we && v == secret && r != secret && (o == mark || k == 3 || k == 4);
		snprintf(t, sizeof(t), "mtldev: confine: %s: commit %#x wait %#x victim %08x own %08x read %08x: %s", what[k], ce, we, v, o, r,
		    ok ? "PASS" : "FAIL");
		sg_log(d, t);
		if (we) {
			break;                                  /* the GPU is gone */
		}
	}
	sg_cmdbuf_free(&mmcb);
}

/*
 * Go file "bb": the window server starts afresh with Metal (the flag SweetMetal looks for, then a restart of backboardd).
 * To test the fall-back: "bk" only stops backboardd; "bs" first notes a boot before that did not last.
 */
extern int proc_listallpids(void *, int);
extern int proc_name(int, void *, uint32_t);
extern int kill(int, int);
extern int reboot(int);
extern int strcmp(const char *, const char *);
static void
restart_window_server(struct sg_device *d, int how)
{
	static int pids[2048];
	char name[64], t[120];
	int c = copy("/private/var/sweet-SweetMetal", BUNDLE "/SweetMetal", 0755);
	if (c) {
		snprintf(t, sizeof(t), "mtldev: SweetMetal not copied (%d): not switching", c);
		sg_log(d, t);
		return;
	}
	mkdir("/private/var/sweet-shaders", 0777);
	chmod("/private/var/sweet-shaders", 0777);
	int f = -1;
	if (how == 'b') {
		f = open("/private/var/sweet-shaders/backboardd-once", 0x601, 0666);
		if (f >= 0) {
			close(f);
		}
	} else if (how == 's') {
		/* as if the boot before had been the first one that did not last (SweetMetal.m struct ws_state) */
		struct { char magic[8], session[40]; uint32_t healthy, bad, pad[2]; } w = { "sweetws", "another-boot", 0, 1, { 0 } };
		w.magic[7] = '1';
		f = open("/private/var/sweet-shaders/window-server", 0x601, 0666);
		if (f >= 0) {
			write(f, &w, sizeof(w));
			close(f);
			chmod("/private/var/sweet-shaders/window-server", 0666);
		}
	}
	int n = proc_listallpids(pids, sizeof(pids));
	for (int i = 0; i < n && i < 2048; i++) {
		if (proc_name(pids[i], name, sizeof(name)) > 0 && strcmp(name, "backboardd") == 0) {
			snprintf(t, sizeof(t), "mtldev: flag %d; stopping backboardd %d: %d", f, pids[i], kill(pids[i], 9));
			sg_log(d, t);
			return;
		}
	}
	snprintf(t, sizeof(t), "mtldev: flag %d; no backboardd among %d processes", f, n);
	sg_log(d, t);
}

/*
 * The job itself only waits for go files and runs each one in a process of
 * its own ("sweet-gputest run TEXT"): a crash costs one try, not a reboot.
 * A new build beside this one (sweet-gputest.new) replaces it first.
 */
#define SELF "/private/var/sweet-gputest"

#define AUDIO "/System/Library/Audio/Plug-Ins/HAL/SweetAudio.driver"

/* "aud": install the audio server's plug-in (SweetAudio.c) and restart the server, which launchd keeps alive */
static void
install_audio(struct sg_device *d)
{
	static int pids[2048];
	char name[64], t[120];
	int m = mkdir(AUDIO, 0755);
	int c1 = copy("/private/var/sweet-SweetAudio", AUDIO "/SweetAudio", 0755);
	int c2 = copy("/private/var/sweet-SweetAudio.plist", AUDIO "/Info.plist", 0644);
	int n = proc_listallpids(pids, sizeof(pids)), k = -1;
	for (int i = 0; c1 == 0 && c2 == 0 && i < n && i < 2048; i++) {
		if (proc_name(pids[i], name, sizeof(name)) > 0 && strcmp(name, "mediaserverd") == 0) {
			k = kill(pids[i], 9);
		}
	}
	snprintf(t, sizeof(t), "mtldev: SweetAudio.driver: folder %d, files %d %d; mediaserverd stopped: %d", m, c1, c2, k);
	sg_log(d, t);
}

/* "vt1", "vt0": VirtualAudio's own trace messages about routing on or off (value + 3 is its log level); needs a server restart */
extern void *CFNumberCreate(void *, long, const void *);
extern void CFPreferencesSetValue(const void *, const void *, const void *, const void *, const void *);
extern unsigned char CFPreferencesSynchronize(const void *, const void *, const void *);
extern const void *const kCFPreferencesCurrentUser, *const kCFPreferencesAnyUser, *const kCFPreferencesAnyHost;

static void
va_trace(struct sg_device *d, int on)
{
	static const char *keys[] = { "traceroutingmanager", "traceroutingutilities", "traceroutinghandler" };
	const uint32_t utf8 = 0x08000100;
	const void *dom = CFStringCreateWithCString(0, "com.apple.coreaudio", utf8);
	const void *users[3] = { CFStringCreateWithCString(0, "mobile", utf8), kCFPreferencesCurrentUser, kCFPreferencesAnyUser };
	int v = 6, ok[3];
	char t[120];
	const void *n = CFNumberCreate(0, 9 /* int */, &v);
	for (int u = 0; u < 3; u++) {
		for (int k = 0; k < 3; k++) {
			CFPreferencesSetValue(CFStringCreateWithCString(0, keys[k], utf8), on ? n : 0, dom, users[u], kCFPreferencesAnyHost);
		}
		ok[u] = CFPreferencesSynchronize(dom, users[u], kCFPreferencesAnyHost);
	}
	snprintf(t, sizeof(t), "mtldev: routing trace %s: saved %d %d %d", on ? "on" : "off", ok[0], ok[1], ok[2]);
	sg_log(d, t);
}

/*
 * "gnss1", "gnss0": locationd's own switch between its GPS interfaces: 1 = through com.apple.gpsd (sweet-gpsd serves it), 0 = the
 * iPhone X's default, Apple's private modem messages, which this modem does not know. locationd starts again to read it.
 */
extern const void *const kCFBooleanTrue;
extern const void *CFPreferencesCopyValue(const void *, const void *, const void *, const void *);
static int
gnss_stop(void)
{
	static int pids[2048];
	char name[64];
	int k = -1, n = proc_listallpids(pids, sizeof(pids));
	for (int i = 0; i < n && i < 2048; i++) {
		if (proc_name(pids[i], name, sizeof(name)) > 0 && strcmp(name, "locationd") == 0) {
			k = kill(pids[i], 9);
		}
	}
	return k;
}

static void
gnss_show(struct sg_device *d, const void *dom, const void *key, const void *const *users)
{
	/* only this one key: the file has positions in it */
	char t[160];
	int v[3];
	for (int u = 0; u < 3; u++) {
		const void *o;
		CFPreferencesSynchronize(dom, users[u], kCFPreferencesAnyHost);
		o = CFPreferencesCopyValue(key, dom, users[u], kCFPreferencesAnyHost);
		v[u] = o == 0 ? -1 : o == kCFBooleanTrue;
	}
	snprintf(t, sizeof(t), "mtldev: GPS through gpsd is now %d %d %d", v[0], v[1], v[2]);
	sg_log(d, t);
}

static void
gnss_switch(struct sg_device *d, char how)
{
	const uint32_t utf8 = 0x08000100;
	const void *dom = CFStringCreateWithCString(0, "com.apple.locationd", utf8), *key = CFStringCreateWithCString(0, "UseNewGnssArchitecture", utf8);
	const void *users[3] = { CFStringCreateWithCString(0, "mobile", utf8), kCFPreferencesCurrentUser, kCFPreferencesAnyUser };
	char t[120];
	int ok, k;
	gnss_show(d, dom, key, users);
	if (how != '0' && how != '1') {
		return;
	}
	k = gnss_stop();        /* it writes the same file: stopped first, and again so that it reads the new value */
	CFPreferencesSetValue(key, how == '1' ? kCFBooleanTrue : 0, dom, users[0], kCFPreferencesAnyHost);
	ok = CFPreferencesSynchronize(dom, users[0], kCFPreferencesAnyHost);
	usleep(1000000);
	snprintf(t, sizeof(t), "mtldev: GPS through gpsd %c: saved %d; locationd stopped: %d %d", how, ok, k, gnss_stop());
	sg_log(d, t);
	usleep(8000000);
	gnss_show(d, dom, key, users);
}

/* "peek NAME BASE ADDR ...": 8 bytes of a running program's memory at each address (hex; BASE = its header, from "gpu sample") */
extern unsigned int mach_task_self_;
extern int task_for_pid(unsigned int, int, unsigned int *);
extern int mach_vm_read_overwrite(unsigned int, uint64_t, uint64_t, uint64_t, uint64_t *);
extern unsigned long long strtoull(const char *, char **, int);

static void
peek(struct sg_device *d, const char *arg)
{
	static int pids[2048];
	char want[40], name[64], t[160], *e;
	int i = 0, pid = -1, n = proc_listallpids(pids, sizeof(pids)), kr;
	unsigned int task = 0;
	uint64_t base, a, v, got;
	while (*arg > ' ' && i < 39) {
		want[i++] = *arg++;
	}
	want[i] = 0;
	for (i = 0; i < n && i < 2048; i++) {
		if (proc_name(pids[i], name, sizeof(name)) > 0 && strcmp(name, want) == 0) {
			pid = pids[i];
		}
	}
	kr = task_for_pid(mach_task_self_, pid, &task);
	snprintf(t, sizeof(t), "mtldev: peek %s: pid %d, task %d", want, pid, kr);
	sg_log(d, t);
	base = strtoull(arg, &e, 16) - 0x100000000ull;
	for (arg = e; kr == 0 && (a = strtoull(arg, &e, 16)) != 0 && e != arg; arg = e) {
		v = got = 0;
		i = mach_vm_read_overwrite(task, a + base, 8, (uint64_t)&v, &got);
		snprintf(t, sizeof(t), "mtldev: peek %llx: %d, %016llx", (unsigned long long)a, i, (unsigned long long)v);
		sg_log(d, t);
	}
}

/*
 * "wb": the scheduler dasd shares out the widgets' refresh budget in slots of 15 minutes, starting where it stopped last
 * time, and saves the new date only at the end. A date from a start with a wrong clock (1970) means two million slots,
 * with a query to coreduetd for every eighth: it never ends. A date before 2020 becomes now, and dasd starts anew.
 */
extern const void *CFDateCreate(void *, double);
extern double CFDateGetAbsoluteTime(const void *);
extern unsigned long CFDateGetTypeID(void), CFGetTypeID(const void *);
extern double CFAbsoluteTimeGetCurrent(void);

static void
widget_budget_date(struct sg_device *d)
{
	static int pids[2048];
	const uint32_t utf8 = 0x08000100;
	const double y2020 = 599529600.0;       /* seconds since 2001 */
	const void *dom = CFStringCreateWithCString(0, "com.apple.dasd.widgetRefreshBudgets", utf8), *key = CFStringCreateWithCString(0, "lastModulation", utf8);
	const void *users[2] = { CFStringCreateWithCString(0, "mobile", utf8), kCFPreferencesCurrentUser };
	double now = CFAbsoluteTimeGetCurrent();
	char name[64], t[160];
	int changed = 0, k = -1;
	for (int u = 0; u < 2; u++) {
		const void *v = CFPreferencesCopyValue(key, dom, users[u], kCFPreferencesAnyHost);
		double was = v && CFGetTypeID(v) == CFDateGetTypeID() ? CFDateGetAbsoluteTime(v) : 0;
		int ok = -1;
		if (v && was < y2020 && now > y2020) {
			CFPreferencesSetValue(key, CFDateCreate(0, now), dom, users[u], kCFPreferencesAnyHost);
			ok = CFPreferencesSynchronize(dom, users[u], kCFPreferencesAnyHost);
			changed += ok == 1;
		}
		snprintf(t, sizeof(t), "mtldev: widget budget date (%s): %s, %.0f s after 2001; now %.0f; saved %d", u ? "own" : "mobile", v ? "there" : "none", was, now, ok);
		sg_log(d, t);
	}
	int n = changed ? proc_listallpids(pids, sizeof(pids)) : 0;
	for (int i = 0; i < n && i < 2048; i++) {
		if (proc_name(pids[i], name, sizeof(name)) > 0 && strcmp(name, "dasd") == 0) {
			k = kill(pids[i], 9);
		}
	}
	snprintf(t, sizeof(t), "mtldev: widget budget date: %d changed; dasd stopped: %d", changed, k);
	sg_log(d, t);
}

/*
 * "pl": reads iOS's power log database (nothing is written): which days the log covers and which were archived. The
 * program aggregated makes one archive for each day since the oldest entry, each a copy of the whole database.
 */
static void
power_log_rows(struct sg_device *d, void *db, const char *sql, int most)
{
	int (*prepare)(void *, const char *, int, void **, const char **) = (int (*)(void *, const char *, int, void **, const char **))dlsym((void *)-2, "sqlite3_prepare_v2");
	int (*step)(void *) = (int (*)(void *))dlsym((void *)-2, "sqlite3_step");
	int (*columns)(void *) = (int (*)(void *))dlsym((void *)-2, "sqlite3_column_count");
	const char *(*text)(void *, int) = (const char *(*)(void *, int))dlsym((void *)-2, "sqlite3_column_text");
	void (*finalize)(void *) = (void (*)(void *))dlsym((void *)-2, "sqlite3_finalize");
	void *q = 0;
	char t[400];
	int r = prepare(db, sql, -1, &q, 0);
	if (r != 0) {
		snprintf(t, sizeof(t), "mtldev: power log: error %d for %.200s", r, sql);
		sg_log(d, t);
		return;
	}
	for (int n = 0; n < most && (r = step(q)) == 100; n++) {
		int at = snprintf(t, sizeof(t), "mtldev: power log:");
		for (int c = 0; c < columns(q) && at < 330; c++) {
			const char *v = text(q, c);
			at += snprintf(t + at, sizeof(t) - (unsigned long)at, " | %.60s", v ? v : "-");
		}
		sg_log(d, t);
	}
	finalize(q);
}

static void
power_log(struct sg_device *d)
{
	static const char *const base = "/private/var/containers/Shared/SystemGroup";
	void *(*od)(const char *) = (void *(*)(const char *))dlsym((void *)-2, "opendir");
	uint8_t *(*rd)(void *) = (uint8_t *(*)(void *))dlsym((void *)-2, "readdir");
	char p[700], t[300];
	uint8_t *e;
	(void)dlopen("/usr/lib/libsqlite3.dylib", 2 | 8);
	int (*sopen)(const char *, void **, int, const char *) = (int (*)(const char *, void **, int, const char *))dlsym((void *)-2, "sqlite3_open_v2");
	int (*wait)(void *, int) = (int (*)(void *, int))dlsym((void *)-2, "sqlite3_busy_timeout");
	void *dir = od(base);
	snprintf(t, sizeof(t), "mtldev: power log: directory %d, sqlite %d", dir != 0, sopen != 0);
	sg_log(d, t);
	while (dir && sopen && (e = rd(dir)) != 0) {            /* the name begins at byte 21 */
		snprintf(p, sizeof(p), "%s/%s/Library/BatteryLife/Archives", base, (char *)e + 21);
		if (access(p, 0) != 0) {
			continue;
		}
		void *a = od(p);
		int n = 0;
		while (a && (e = rd(a)) != 0) {
			if (e[21] != '.' && n++ < 3) {
				snprintf(t, sizeof(t), "mtldev: power log: archive file %.120s", (char *)e + 21);
				sg_log(d, t);
			}
		}
		snprintf(t, sizeof(t), "mtldev: power log: %d archive files", n);
		sg_log(d, t);
		snprintf(p + strlen(p) - 8, 40, "CurrentPowerlog.PLSQL");
		void *db = 0;
		int r = sopen(p, &db, 1, 0);
		snprintf(t, sizeof(t), "mtldev: power log: database opens: %d", r);
		sg_log(d, t);
		if (r != 0) {
			continue;
		}
		(void)wait(db, 5000);
		power_log_rows(d, db, "select page_count * page_size, page_count from pragma_page_count(), pragma_page_size()", 1);
		power_log_rows(d, db, "select name, sql from sqlite_master where type = 'table' and name like '%rchive%'", 6);
		power_log_rows(d, db, "select 'archives', count(*), datetime(min(StartDate), 'unixepoch'), datetime(max(StartDate), 'unixepoch') from PLStorageOperator_EventPoint_Archive", 1);
		/* the log's start is the older one of these two tables' first entries (PLFileStats logStartDate) */
		power_log_rows(d, db, "select 'battery', count(*), datetime(min(timestamp), 'unixepoch'), datetime(max(timestamp), 'unixepoch') from PLBatteryAgent_EventBackward_Battery", 1);
		power_log_rows(d, db, "select 'network', count(*), datetime(min(timestamp), 'unixepoch'), datetime(max(timestamp), 'unixepoch') from PLNetworkAgent_EventBackward_CumulativeNetworkUsage", 1);
		snprintf(p + strlen(p) - 21, 40, "sweet-old-powerlog.PLSQL");
		void *before = 0;
		if (access(p, 0) == 0 && sopen(p, &before, 1, 0) == 0) {
			power_log_rows(d, before, "select 'set aside: battery', count(*), datetime(min(timestamp), 'unixepoch'), datetime(max(timestamp), 'unixepoch') from PLBatteryAgent_EventBackward_Battery", 1);
			power_log_rows(d, before, "select 'set aside: network', count(*), datetime(min(timestamp), 'unixepoch'), datetime(max(timestamp), 'unixepoch') from PLNetworkAgent_EventBackward_CumulativeNetworkUsage", 1);
		}
		/* the tables with entries from before 2020: how many of how many, their numbers, their dates */
		void *q = 0;
		int (*prepare)(void *, const char *, int, void **, const char **) = (int (*)(void *, const char *, int, void **, const char **))dlsym((void *)-2, "sqlite3_prepare_v2");
		int (*step)(void *) = (int (*)(void *))dlsym((void *)-2, "sqlite3_step");
		const char *(*text)(void *, int) = (const char *(*)(void *, int))dlsym((void *)-2, "sqlite3_column_text");
		void (*finalize)(void *) = (void (*)(void *))dlsym((void *)-2, "sqlite3_finalize");
		if (prepare(db, "select m.name from sqlite_master m where m.type = 'table' and exists (select 1 from pragma_table_info(m.name) where name = 'timestamp')", -1, &q, 0) == 0) {
			while (step(q) == 100) {
				snprintf(p, sizeof(p), "select substr('%.120s', 3), count(*), (select count(*) from '%.120s'), min(id), max(id), datetime(min(timestamp), 'unixepoch'), datetime(max(timestamp), 'unixepoch') from '%.120s' where timestamp < 1577836800 having count(*) > 0", text(q, 0), text(q, 0), text(q, 0));
				power_log_rows(d, db, p, 1);
			}
			finalize(q);
		}
	}
}

/*
 * "pw": moves a power log with entries from before 2020 (a start with a wrong clock) aside, in the same folder, and stops
 * aggregated, which then begins a new one. Nothing is deleted; it does nothing if an earlier one was already set aside.
 */
static void
power_log_aside(struct sg_device *d)
{
	static const char *const base = "/private/var/containers/Shared/SystemGroup", *const ends[3] = { "", "-wal", "-shm" };
	static int pids[2048];
	void *(*od)(const char *) = (void *(*)(const char *))dlsym((void *)-2, "opendir");
	uint8_t *(*rd)(void *) = (uint8_t *(*)(void *))dlsym((void *)-2, "readdir");
	(void)dlopen("/usr/lib/libsqlite3.dylib", 2 | 8);
	int (*sopen)(const char *, void **, int, const char *) = (int (*)(const char *, void **, int, const char *))dlsym((void *)-2, "sqlite3_open_v2");
	int (*sclose)(void *) = (int (*)(void *))dlsym((void *)-2, "sqlite3_close");
	int (*wait)(void *, int) = (int (*)(void *, int))dlsym((void *)-2, "sqlite3_busy_timeout");
	int (*prepare)(void *, const char *, int, void **, const char **) = (int (*)(void *, const char *, int, void **, const char **))dlsym((void *)-2, "sqlite3_prepare_v2");
	int (*step)(void *) = (int (*)(void *))dlsym((void *)-2, "sqlite3_step");
	int (*number)(void *, int) = (int (*)(void *, int))dlsym((void *)-2, "sqlite3_column_int");
	void (*finalize)(void *) = (void (*)(void *))dlsym((void *)-2, "sqlite3_finalize");
	char p[400], from[440], to[440], name[64], t[200];
	uint8_t *e;
	void *dir = od(base);
	while (dir && sopen && (e = rd(dir)) != 0) {
		snprintf(p, sizeof(p), "%s/%s/Library/BatteryLife/", base, (char *)e + 21);
		snprintf(from, sizeof(from), "%sCurrentPowerlog.PLSQL", p);
		snprintf(to, sizeof(to), "%ssweet-old-powerlog.PLSQL", p);
		if (access(from, 0) != 0) {
			continue;
		}
		void *db = 0, *q = 0;
		int old = -1, moved[3] = { -1, -1, -1 }, k = -1;
		if (sopen(from, &db, 1, 0) == 0) {
			(void)wait(db, 5000);
			if (prepare(db, "select count(*) from PLStorageOperator_EventPoint_Archive where StartDate < 1577836800", -1, &q, 0) == 0) {
				old = step(q) == 100 ? number(q, 0) : -1;
				finalize(q);
			}
			(void)sclose(db);
		}
		int there = access(to, 0) == 0;
		if (old > 0 && !there && CFAbsoluteTimeGetCurrent() > 599529600.0) {
			for (int i = 0; i < 3; i++) {
				snprintf(from, sizeof(from), "%sCurrentPowerlog.PLSQL%s", p, ends[i]);
				snprintf(to, sizeof(to), "%ssweet-old-powerlog.PLSQL%s", p, ends[i]);
				moved[i] = rename(from, to);
			}
			int n = moved[0] == 0 ? proc_listallpids(pids, sizeof(pids)) : 0;
			for (int i = 0; i < n && i < 2048; i++) {
				if (proc_name(pids[i], name, sizeof(name)) > 0 && strcmp(name, "aggregated") == 0) {
					k = kill(pids[i], 9);
				}
			}
		}
		snprintf(t, sizeof(t), "mtldev: power log: %d archives from before 2020, set aside before: %d; moved %d %d %d; aggregated stopped: %d", old, there, moved[0], moved[1], moved[2], k);
		sg_log(d, t);
	}
}

/*
 * "wn": what "which network are we on" gives, as wifid asks it: the bare ioctl with its error code, the same after the
 * two clock calls and the log call that Apple's library makes before it reads the code, then the library itself.
 */
extern int ioctl(int, unsigned long, ...), socket(int, int, int), close(int);
extern int *__error(void);
extern int mach_timebase_info(void *);
extern uint64_t mach_absolute_time(void);

static void
wifi_network_answer(struct sg_device *d)
{
	static uint8_t data[2048];
	struct { char name[16]; uint32_t type, value, length, pad; void *data; } r = { "en0", 103, 0, 1164, 0, data };
	char t[200];
	uint32_t tb[2];
	void *io = dlopen("/System/Library/PrivateFrameworks/IO80211.framework/IO80211", 2);
	uint8_t (*enabled)(void *, uint8_t) = (uint8_t (*)(void *, uint8_t))dlsym((void *)-2, "os_log_type_enabled");
	void *log = dlsym((void *)-2, "_os_log_default");
	int (*aopen)(void **) = (int (*)(void **))dlsym(io, "Apple80211Open");
	int (*abind)(void *, const void *) = (int (*)(void *, const void *))dlsym(io, "Apple80211BindToInterface");
	int (*current)(void *, const void **) = (int (*)(void *, const void **))dlsym(io, "Apple80211CopyCurrentNetwork");
	int s = socket(2, 2, 0), e[4] = { -1, -1, -1, -1 };
	*__error() = 77;
	int ret = ioctl(s, 0xc02869c9, &r);
	e[0] = *__error();
	(void)mach_absolute_time();
	e[1] = *__error();
	(void)mach_timebase_info(tb);
	e[2] = *__error();
	int on = enabled && log ? enabled(log, 0) : -1;
	e[3] = *__error();
	snprintf(t, sizeof(t), "mtldev: network ioctl: returns %d, code %d; after the clock %d, the timebase %d, the log question (%d) %d", ret, e[0], e[1], e[2], on, e[3]);
	sg_log(d, t);
	close(s);
	void *h = 0;
	const void *net = 0;
	int o = aopen ? aopen(&h) : -1, b = o == 0 && abind ? abind(h, CFStringCreateWithCString(0, "en0", 0x08000100)) : -1;
	*__error() = 77;
	int c = b == 0 && current ? current(h, &net) : -1;
	snprintf(t, sizeof(t), "mtldev: Apple80211: open %d, bind %d; current network: returns %d, code %d, %s", o, b, c, *__error(), net ? "a network" : "none");
	sg_log(d, t);
}

/* "va1", "va0": Apple's VirtualAudio.plugin (routing, volume, the device programs play on) back in place or away again */
static void
virtual_audio(struct sg_device *d, int on)
{
	static int pids[2048];
	char name[64], t[120];
	const char *in = "/Library/Audio/Plug-Ins/HAL/VirtualAudio.plugin", *off = "/Library/Audio/Plug-Ins/HAL.disabled/VirtualAudio.plugin";
	int r = rename(on ? off : in, on ? in : off), k = -1;
	int n = proc_listallpids(pids, sizeof(pids));
	for (int i = 0; r == 0 && i < n && i < 2048; i++) {
		if (proc_name(pids[i], name, sizeof(name)) > 0 && strcmp(name, "mediaserverd") == 0) {
			k = kill(pids[i], 9);
		}
	}
	snprintf(t, sizeof(t), "mtldev: VirtualAudio.plugin %s: %d; mediaserverd stopped: %d", on ? "on" : "off", r, k);
	sg_log(d, t);
}

/*
 * "ct": what a program is told about the mobile network, by the calls SpringBoard's status bar uses. States only.
 */
static void
ask_telephony(struct sg_device *d)
{
	char t[200], w[100];
	int (*get)(void *, char *, long, uint32_t) = (int (*)(void *, char *, long, uint32_t))dlsym((void *)-2, "CFStringGetCString");
	void *mg = dlopen("/usr/lib/libMobileGestalt.dylib", 2);
	int (*yes)(void *) = (int (*)(void *))dlsym(mg, "MGGetBoolAnswer");
	static const char *const ask[] = { "telephony", "cellular-data", "sms", "HasBaseband", "SupportsSOS" };
	for (unsigned i = 0; yes && i < sizeof(ask) / sizeof(ask[0]); i++) {
		snprintf(t, sizeof(t), "ct: MobileGestalt %s: %d", ask[i], yes(CFStringCreateWithCString(0, ask[i], 0x08000100)));
		sg_log(d, t);
	}
	void *ct = dlopen("/System/Library/Frameworks/CoreTelephony.framework/CoreTelephony", 2);
	static const char *const state[] = { "CTRegistrationGetStatus", "CTSIMSupportGetSIMStatus" };
	for (unsigned i = 0; i < 2; i++) {
		void *(*f)(void) = (void *(*)(void))dlsym(ct, state[i]);
		void *v = f ? f() : 0;
		w[0] = 0;
		if (v) {
			get(v, w, sizeof(w), 0x08000100);
		}
		snprintf(t, sizeof(t), "ct: %s: %s", state[i], v ? w : f ? "nothing" : "no such call");
		sg_log(d, t);
	}
	int (*bars)(void) = (int (*)(void))dlsym(ct, "CTIndicatorsGetSignalStrength");
	snprintf(t, sizeof(t), "ct: signal %d", bars ? bars() : -1);
	sg_log(d, t);
}

/* "send N": CommCenter may send texts and call for N seconds (SweetBaseband.c, held_back), 90 at most */
static void
allow_sending(struct sg_device *d, const char *text)
{
	char t[100];
	int n = 0, f = open("/private/var/sweet-radio-send", 0x601, 0644);
	for (; *text >= '0' && *text <= '9' && n < 90; text++) {
		n = n * 10 + (*text - '0');
	}
	n = n > 90 ? 90 : n;
	if (f >= 0) {
		close(f);
	}
	snprintf(t, sizeof(t), "mtldev: sending allowed for %d s: %s", n, f >= 0 ? "yes" : "no file");
	sg_log(d, t);
	for (int i = 0; i < n; i++) {
		usleep(1000000);
	}
	int r = unlink("/private/var/sweet-radio-send");
	snprintf(t, sizeof(t), "mtldev: sending held back again: %s", r == 0 || access("/private/var/sweet-radio-send", 0) ? "yes" : "NO");
	sg_log(d, t);
}

/* "cc": CommCenter starts again, with sweet-SweetBaseband.new if it is there (a new file, not new contents in the
 * old one: the kernel keeps the signature of a file it has run) */
static void
restart_commcenter(struct sg_device *d)
{
	static int pids[2048];
	char name[64], t[120];
	int r = rename("/private/var/sweet-SweetBaseband.new", "/private/var/sweet-SweetBaseband.dylib"), k = -1;
	int n = proc_listallpids(pids, sizeof(pids));
	for (int i = 0; i < n && i < 2048; i++) {
		if (proc_name(pids[i], name, sizeof(name)) > 0 && strcmp(name, "CommCenter") == 0) {
			k = kill(pids[i], 9);
		}
	}
	snprintf(t, sizeof(t), "mtldev: new modem library: %d; CommCenter stopped: %d", r, k);
	sg_log(d, t);
}

static int
run_child(struct sg_device *d, char *text)
{
	char t[120];
	int pid = 0, st = 0;
	char *const av[] = { "sweet-gputest", "run", text, 0 };
	static char *const env[] = { 0 };
	int r = posix_spawn(&pid, SELF, 0, 0, av, env);
	if (r == 0 && text[0] == 'l' && text[1] == 's') {
		/* a LaunchServices call may never return: our own child is stopped after 4 minutes */
		int k = 0;
		while (waitpid(pid, &st, 1 /* WNOHANG */) == 0) {
			if (++k == 2400) {
				sg_log(d, "mtldev: no end after 4 minutes: stopped");
				kill(pid, 9);
			}
			usleep(100000);
		}
	} else if (r == 0) {
		waitpid(pid, &st, 0);
	}
	snprintf(t, sizeof(t), "mtldev: run over: spawn %d, status %#x", r, st);
	sg_log(d, t);
	return r ? r : st;
}

/* "sbx": is a program that asks for a BlastDoor profile confined, and an ordinary one not? (sandboxtest.c) */
static void
sandbox_test(struct sg_device *d)
{
	static const struct { const char *path; int want; } what[2] = {
		{ "/private/var/sweet-sbx-confined-3", 48 }, { "/private/var/sweet-sbx-plain-3", 31 } };
	static char *const env[] = { 0 };
	for (int i = 0; i < 2; i++) {
		char t[120];
		int pid = 0, st = 0;
		char *const av[] = { "sandboxtest", 0 };
		int r = posix_spawn(&pid, what[i].path, 0, 0, av, env);
		if (r == 0) {
			waitpid(pid, &st, 0);
		}
		snprintf(t, sizeof(t), "mtldev: %s: spawn %d, status %#x: %s", what[i].path, r, st,
		    r == 0 && st == what[i].want << 8 ? "PASS" : "FAIL");
		sg_log(d, t);
	}
}

static int
supervise(int again)
{
	struct sg_device d;
	static char text[80];
	(void)sg_open(&d);
	if (!again) {
		/* every boot: SpringBoard aborts without the wallpaper extensions: those unknown are registered; all, if asking failed */
		static char ls[] = "ls", all[] = "lsf";
		if (run_child(&d, ls)) {
			run_child(&d, all);
		}
	}
	sg_log(&d, "mtldev: waiting for " GO);
	for (;;) {
		usleep(300000);
		if (access(GO, 0)) {
			continue;
		}
		if (access(SELF ".new", 0) == 0 && rename(SELF ".new", SELF) == 0) {
			static char *const av[] = { "sweet-gputest", "again", 0 };
			execv(SELF, av);        /* the new build finds the go file */
		}
		usleep(200000);                 /* the upload is one write behind the name */
		long n = 0;
		int f = open(GO, 0);
		if (f >= 0) {
			n = read(f, text, sizeof(text) - 1);
			close(f);
		}
		text[n > 0 ? n : 0] = 0;
		unlink(GO);
		run_child(&d, text);
	}
}

void photo_add(struct sg_device *d);

int
main(int argc, char **argv)
{
	if (argc < 3) {
		return supervise(argc == 2);
	}
	struct sg_device d;
	struct sg_buffer b;
	char t[120], n[64] = "?";
	int r = sg_open(&d);
	for (int i = 0; i < 300 && (r = sg_buffer_new(&d, &b, 4096)) == (int)0xe00002d8; i++) {
		usleep(1000000);
	}
	mkdir("/private/var/sweet-shaders-apps", 0777);         /* SweetMetal.m: the apps' compiled shaders */
	chmod("/private/var/sweet-shaders-apps", 0777);
	mkdir(BUNDLE, 0755);
	int c1 = copy("/private/var/sweet-SweetMetal", BUNDLE "/SweetMetal", 0755);
	int c2 = copy("/private/var/sweet-SweetMetal.plist", BUNDLE "/Info.plist", 0644);
	snprintf(t, sizeof(t), "mtldev: HakiosGPU %#x; bundle copied: %d %d", r, c1, c2);
	sg_log(&d, t);
	/*
	 * boot 264/266: jetsam killed us (per-process limit) when IOSurfaceLookup
	 * mapped an 11 MB screen surface, launchd's JetsamMemoryLimit or not.
	 * As root, raise our own limit: MEMORYSTATUS_CMD_GET_MEMLIMIT_PROPERTIES
	 * (8) to log it, MEMORYSTATUS_CMD_SET_MEMLIMIT_PROPERTIES (7) to 200 MB.
	 */
	{
		int32_t lim[4] = { 0, 0, 0, 0 };
		int g8 = memorystatus_control(8, getpid(), 0, lim, sizeof(lim));
		/* command 6 is compiled out of this kernel (CONFIG_JETSAM off); 7, SET_MEMLIMIT_PROPERTIES, is not */
		int32_t want[4] = { 200, 0, 200, 0 }, now[4] = { 0, 0, 0, 0 };
		int s7 = memorystatus_control(7, getpid(), 0, want, sizeof(want));
		(void)memorystatus_control(8, getpid(), 0, now, sizeof(now));
		snprintf(t, sizeof(t), "mtldev: memory limit %d MB (get %d); set to 200 MB: %d, now %d MB", lim[0], g8, s7, now[0]);
		sg_log(&d, t);
	}
	/*
	 * Boot 280: the phone froze in the texture test (the whole SoC, no USB):
	 * it runs last, and only when the go file says "tex".
	 */
	char gotext[80] = "";
	for (unsigned i = 0; i < sizeof(gotext) - 1 && argv[2][i]; i++) {
		gotext[i] = argv[2][i];
	}
	if (gotext[0] == 'b' && (gotext[1] == 'b' || gotext[1] == 'k' || gotext[1] == 's')) {
		(void)sg_open(&d);
		restart_window_server(&d, gotext[1]);
		return 0;
	}
	if (gotext[0] == 'r' && gotext[1] == 's' && gotext[2] == 't') {       /* kernel 0387: an orderly restart */
		(void)sg_open(&d);
		sg_log(&d, "mtldev: restart");
		int e = reboot(0);
		snprintf(t, sizeof(t), "mtldev: reboot() came back: %d", e);
		sg_log(&d, t);
		return 0;
	}
	if (gotext[0] == 'a' && gotext[1] == 'u' && gotext[2] == 'd') {
		(void)sg_open(&d);
		install_audio(&d);
		return 0;
	}
	if (gotext[0] == 'c' && gotext[1] == 'c') {
		(void)sg_open(&d);
		restart_commcenter(&d);
		return 0;
	}
	if (gotext[0] == 'c' && gotext[1] == 't') {
		(void)sg_open(&d);
		ask_telephony(&d);
		return 0;
	}
	if (strncmp(gotext, "gnss", 4) == 0) {
		(void)sg_open(&d);
		gnss_switch(&d, gotext[4]);
		return 0;
	}
	if (strncmp(gotext, "peek ", 5) == 0) {
		(void)sg_open(&d);
		peek(&d, gotext + 5);
		return 0;
	}
	if (strncmp(gotext, "mgt", 3) == 0) {           /* /private/var/sweet-mgt: MobileGestalt's 20 byte ids; which are this phone's */
		static uint8_t ids[20 * 400];
		(void)sg_open(&d);
		int f = open("/private/var/sweet-mgt", 0);
		long n = f < 0 ? 0 : read(f, ids, sizeof(ids));
		void *mg = dlopen("/usr/lib/libMobileGestalt.dylib", 2);
		int (*is)(const void *) = mg ? (int (*)(const void *))dlsym(mg, "MGIsDeviceOfType") : 0;
		for (long i = 0; is && (i + 1) * 20 <= n; i++) {
			uint32_t id[5];
			for (int k = 0; k < 20; k++) {
				((uint8_t *)id)[k] = ids[i * 20 + k];
			}
			if (is(id)) {
				char l[60];
				snprintf(l, sizeof(l), "mtldev: mgt: this phone is %d", (int)i);
				sg_log(&d, l);
			}
		}
		sg_log(&d, n > 0 && is ? "mtldev: mgt: done" : "mtldev: mgt: nothing to ask");
		return 0;
	}
	if (strncmp(gotext, "sbx", 3) == 0) {
		(void)sg_open(&d);
		sandbox_test(&d);
		return 0;
	}
	if (strncmp(gotext, "send ", 5) == 0) {
		(void)sg_open(&d);
		allow_sending(&d, gotext + 5);
		return 0;
	}
	if (gotext[0] == 'w' && gotext[1] == 'b') {
		(void)sg_open(&d);
		widget_budget_date(&d);
		return 0;
	}
	if (gotext[0] == 'w' && gotext[1] == 'n') {
		(void)sg_open(&d);
		wifi_network_answer(&d);
		return 0;
	}
	if (gotext[0] == 'p' && gotext[1] == 'w') {
		(void)sg_open(&d);
		power_log_aside(&d);
		return 0;
	}
	if (gotext[0] == 'p' && gotext[1] == 'l') {
		(void)sg_open(&d);
		power_log(&d);
		return 0;
	}
	if (gotext[0] == 'v' && gotext[1] == 't') {
		(void)sg_open(&d);
		va_trace(&d, gotext[2] == '1');
		return 0;
	}
	if (gotext[0] == 'v' && gotext[1] == 'a') {
		(void)sg_open(&d);
		virtual_audio(&d, gotext[2] == '1');
		return 0;
	}
	if (gotext[0] == 'h' && gotext[1] == 'a' && gotext[2] == 'l') {
		(void)sg_open(&d);
		hal_test(&d);
		return 0;
	}
	if (gotext[0] == 'm' && gotext[1] == 'i' && gotext[2] == 'c') {
		(void)sg_open(&d);
		mic_test(&d);
		return 0;
	}
	if (gotext[0] == 'n' && gotext[1] == 'e' && gotext[2] == 't') {
		extern void net_test(struct sg_device *, const char *);     /* nettest.c */
		(void)sg_open(&d);
		net_test(&d, gotext + 3);
		return 0;
	}
	if (gotext[0] == 'p' && gotext[1] == 'h' && gotext[2] == 'o') {
		(void)sg_open(&d);
		photo_add(&d);
		return 0;
	}
	if (gotext[0] == 'k' && gotext[1] == 'e' && gotext[2] == 'l') {
		(void)sg_open(&d);
		kel(&d);
		return 0;
	}
	if (gotext[0] == 'k' && gotext[1] == 'e' && gotext[2] == 'v') {
		(void)sg_open(&d);
		kev(&d);
		return 0;
	}
	if (gotext[0] == 'w' && gotext[1] == 'p' && gotext[2] == 'r') {
		(void)sg_open(&d);
		wallpaper(&d);
		return 0;
	}
	if (gotext[0] == 't' && gotext[1] == 'z' && gotext[2] <= ' ') {
		(void)sg_open(&d);
		timezone_set(&d);
		return 0;
	}
	if (gotext[0] == 'r' && gotext[1] == 'c' && gotext[2] == 'v') {
		(void)sg_open(&d);
		receiver_test(&d);
		return 0;
	}
	if (gotext[0] == 's' && gotext[1] == 'n' && gotext[2] == 'd') {
		(void)sg_open(&d);
		sound_test(&d);
		return 0;
	}
	if (gotext[0] == 'm' && gotext[1] == 'g') {
		(void)sg_open(&d);
		/* alone: what the backup asks for (MobileBackup ends the program if one is missing) */
		gestalt_ask(&d, gotext[2] == ' ' ? gotext + 3 : "DeviceClass UniqueDeviceID SerialNumber ProductType BuildVersion ProductVersion "
		    "DeviceColor DeviceEnclosureColor DeviceCoverGlassColor DeviceHousingColor DeviceBackingColor HWModelStr marketing-name ReleaseType");
		return 0;
	}
	if (gotext[0] == 'd' && gotext[1] == 'i' && gotext[2] == 's' && gotext[3] == 'k') {
		(void)sg_open(&d);
		disk_speed(&d);
		return 0;
	}
	if (gotext[0] == 'x' && gotext[1] == 'p' && gotext[2] == 'c' && gotext[3] == ' ') {
		(void)sg_open(&d);
		xpc_wake(&d, gotext + 4);
		return 0;
	}
	if (gotext[0] == 'a' && gotext[1] == 'p') {
		(void)sg_open(&d);
		if (gotext[2] == 'l') {
			app_list(&d);
		} else {
			app_open(&d, gotext + 3);
		}
		return 0;
	}
	if (gotext[0] == 'l' && gotext[1] == 's' && gotext[2] == 'r') {
		(void)sg_open(&d);
		ls_register_list(&d);
		ls_query(&d);
		return 0;
	}
	if (gotext[0] == 'l' && gotext[1] == 's' && gotext[2] == 'R') {
		(void)sg_open(&d);
		ls_rebuild(&d);
		ls_query(&d);
		return 0;
	}
	if (gotext[0] == 'l' && gotext[1] == 's' && gotext[2] == 'q') {
		(void)sg_open(&d);
		ls_query(&d);
		return 0;
	}
	if (gotext[0] == 'l' && gotext[1] == 's') {
		(void)sg_open(&d);
		ls_register_posters(&d, gotext[2] == 'f' ? 2 : gotext[2] != 'k');     /* "lsf": all; "lsk": only asks */
		return 0;
	}
	int want_tex = gotext[0] == 't' && gotext[1] == 'e' && gotext[2] == 'x';
	int want_air = gotext[0] == 'a' && gotext[1] == 'i' && gotext[2] == 'r';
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
		metal_draw(&d, dev);
		metal_vcolor(&d, dev);
		metal_surface(&d, dev);
		if (want_tex) {
			sg_log(&d, "mtldev: texture test (go file: tex)");
			metal_uvmap(&d, dev);
			metal_texture(&d, dev);
			metal_blend(&d, dev);
		}
		if (gotext[0] == 'd' && gotext[1] == 'z') {
			metal_depth(&d, dev);
			goto done;
		}
		if (gotext[0] == 'd') {
			id v = ((id (*)(id, SEL))objc_msgSend)(objc_getClass("MTLFunctionConstantValues"), SEL_("new"));
			dump_class(&d, v ? object_getClass(v) : 0);
			dump_class(&d, objc_getClass("MTLFunctionConstant"));
			dump_class(&d, objc_getClass("MTLFunctionConstantInternal"));
		}
		if (gotext[0] == 'k') {
			metal_kernels(&d, dev);
			goto done;
		}
		if (gotext[0] == 'c' && gotext[1] == 'a') {
			ca_test(&d, dev);
			goto done;
		}
		if (gotext[0] == 'm' && gotext[1] == 'm') {
			mm_test(&d);
			goto done;
		}
		if (want_air) {
			sg_log(&d, "mtldev: compiled shader test (go file: air)");
			surface_test(&d, dev);
			odd_surface_test(&d, dev, 0);
			odd_surface_test(&d, dev, 1);
			lock_test(&d);
			rows_test(&d);
			metal_blit(&d, dev);
			metal_compiled(&d, dev);
			metal_textures(&d, dev);
			metal_points(&d, dev);
			metal_draws(&d, dev);
			metal_kernels(&d, dev);
		}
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
done:
	sg_close(&d);
	return 0;
}
