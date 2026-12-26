/*
 * SweetMetal: the plug-in Metal.framework loads for the lavender GPU
 * (Adreno 512), over the sgpu library (tools/ios/sgpu.c). How Metal finds
 * it (hakios-metal's window-server/docs, MIT, github.com/oosexgang/hakios-metal,
 * took it apart; this follows the shape of its plugin/HakiosMetal.m):
 * MTLRegisterDevices matches IOAcceleratorES (kernel patches 0138 + 0279,
 * boot-arg sweetmetal=1), reads MetalPluginName (the bundle in
 * /System/Library/Extensions) and MetalPluginClassName, takes the class
 * with -[NSBundle classNamed:], insists on a subclass of its private
 * _MTLDevice, and sends -initWithAcceleratorPort:. MTLAddDevice asserts the
 * protocols MTLDevice and MTLDeviceSPI.
 *
 * Boots 246-250: a class made at run time (objc_allocateClassPair) was
 * never taken: -[NSBundle classNamed:] answers only classes whose image is
 * the bundle's. So the classes are compiled here, the device on _MTLDevice
 * as Metal exports it for its GPU drivers (tools/ios/Metal.tbd), without
 * the SDK: the few declarations needed are below. Boot 254: Metal gives
 * the device (MTLCreateSystemDefaultDevice).
 *
 * Step two (this): the objects of a compute pass, on NSObject: MTLBuffer
 * (an sgpu buffer), MTLCommandQueue, MTLCommandBuffer (an sgpu command
 * buffer), MTLComputeCommandEncoder, MTLComputePipelineState. With no
 * shader compiler yet, a pipeline is made from ir3 words by the private
 * -sweetComputePipelineWithWords:count:fullRegisters: (cs_fill.asm and the
 * like). The binding ABI of such a kernel: [[buffer(i)]] is the constant
 * vec4 c(i): a buffer's GPU address in .xy, or the bytes of -setBytes: (at
 * most 16). The workgroup id is in r48.xyz, the local id in r0.xyz.
 *
 * Step three: drawing. MTLTexture (BGRA8/RGBA8, linear, on an sgpu
 * buffer), a render pipeline and MTLRenderCommandEncoder over sg_draw. No
 * compiler yet, so every render pipeline is the same fixed one: the
 * position is [[buffer(0)]] of the vertex stage (float4 a vertex, or
 * -setVertexBytes:), the colour is the fragment stage's [[buffer(0)]]
 * (float4, -setFragmentBytes:). A clear load action is a full-screen
 * triangle of the clear colour.
 *
 * Only the test program (sweet-gputest) gets a device: every other process
 * gets nil, as before 0279, so that CoreAnimation and the rest keep their
 * CPU paths until the device can do real work.
 */
#include "sgpu.h"
#include "fs_vcolor.h"
#include "fs_tex.h"
#include "swcomp.h"

typedef signed char BOOL;
@class Protocol;
extern Protocol *objc_getProtocol(const char *);
extern int class_addProtocol(Class, Protocol *);
typedef void (*IMP)(void);
extern IMP class_replaceMethod(Class, SEL, IMP, const char *);
extern const char *sel_getName(SEL);
struct objc_method_description { SEL name; char *types; };
extern struct objc_method_description protocol_getMethodDescription(Protocol *, SEL, BOOL, BOOL);
typedef void (*IMP)(void);
extern BOOL class_addMethod(Class, SEL, IMP, const char *);
extern id class_createInstance(Class, size_t);
extern const char *NSGetSizeAndAlignment(const char *, unsigned long *, unsigned long *);
typedef const struct __CFString *CFStringRef;
extern CFStringRef CFStringCreateWithCString(void *, const char *, uint32_t);
extern int CFStringGetCString(CFStringRef, char *, long, uint32_t);
extern const char *getprogname(void);
extern int snprintf(char *, size_t, const char *, ...);
extern int strcmp(const char *, const char *);
extern int strncmp(const char *, const char *, size_t);
extern size_t strlen(const char *);
extern uint32_t IOSurfaceGetID(void *);
extern uint32_t IOSurfaceGetSeed(void *);       /* counts the times it was written */
extern void *IOSurfaceGetBaseAddress(void *);
extern int IOSurfaceLock(void *, uint32_t, uint32_t *);         /* option 1: to read only */
extern int IOSurfaceUnlock(void *, uint32_t, uint32_t *);
extern void *malloc(size_t);
extern void free(void *);
extern void *memcpy(void *, const void *, size_t);
extern void *memset(void *, int, size_t);
extern int open(const char *, int, ...);
extern long read(int, void *, size_t);
extern int close(int);
extern const void *CFErrorCreate(void *, CFStringRef, long, const void *);
extern const void *CFDictionaryCreate(void *, const void **, const void **, long, const void *, const void *);
extern const char kCFTypeDictionaryKeyCallBacks[], kCFTypeDictionaryValueCallBacks[];
extern const CFStringRef kCFErrorLocalizedDescriptionKey;
extern id objc_getClass(const char *);
extern long lseek(int, long, int);
extern void *dispatch_data_create_map(void *, const void **, size_t *);
extern BOOL CFURLGetFileSystemRepresentation(void *, BOOL, unsigned char *, long);

typedef struct { uint64_t width, height, depth; } MTLSize;
typedef struct { uint64_t location, length; } NSRange;
typedef struct { uint64_t x, y, z; } MTLOrigin;
typedef struct { MTLOrigin origin; MTLSize size; } MTLRegion;
typedef struct { double red, green, blue, alpha; } MTLClearColor;
typedef struct { double x, y, w, h, znear, zfar; } MTLViewport;
typedef struct { uint64_t x, y, w, h; } MTLScissorRect;
typedef struct { uint32_t v; } os_unfair_lock;
extern void os_unfair_lock_lock(os_unfair_lock *);
extern void os_unfair_lock_unlock(os_unfair_lock *);
extern void *realloc(void *, size_t);
extern void *dispatch_queue_create(const char *, void *);
extern void dispatch_async_f(void *, void *, void (*)(void *));
extern void *dispatch_group_create(void);
extern void dispatch_group_enter(void *);
extern void dispatch_group_leave(void *);
extern long dispatch_group_wait(void *, uint64_t);
extern void dispatch_release(void *);
extern void *_Block_copy(const void *);
extern void _Block_release(const void *);
extern void *objc_autoreleasePoolPush(void);
extern void objc_autoreleasePoolPop(void *);
extern id objc_msgSend(void);
extern SEL sel_registerName(const char *);
extern Class object_getClass(id);
#define MSG(ret, ...) ((ret (*)(id, SEL, ##__VA_ARGS__))objc_msgSend)

__attribute__((objc_root_class))
@interface NSObject {
	Class isa;
}
+ (Class)class;
- (id)retain;
- (void)release;
- (id)autorelease;
- (void)dealloc;
@end
@interface _MTLDevice : NSObject
- (id)init;
@end

@interface SweetMetalDevice : _MTLDevice
@end

static struct sg_device dev;            /* HakiosGPU: the kernel log and the GPU work */
/* the fixed render pipeline's programs (gputest's, boot 224): VS position = r0 (the attribute); FS colour = c0 */
static const uint32_t vs_pass[32] = { 0, 0, 0, 0, 0, 0x03000000 };             /* nop, nop, end */
static const uint32_t fs_const[32] = {
	0x00000000, 0x20244000, 0x00000001, 0x20244001,         /* mov.f32f32 r0.x/y, c0.x/y */
	0x00000002, 0x20244002, 0x00000003, 0x20244003,         /* r0.z/w */
	0x00000000, 0x00000500, 0x00000000, 0x03000000,         /* (rpt5)nop, end */
};
static struct sg_kernel kvs, kfs, kvs2, kfsvc;  /* kvs2/kfsvc: the vertex-colour pipeline (position r0, colour r1) */
static struct sg_kernel kfstex;                 /* the texture pipeline's FS (fs_tex.asm) */
static struct sg_buffer border;                 /* zeroed border colours for the sampler */
static struct sg_buffer fullscreen;     /* the clear's quad, a strip within the viewport (boot 258: a triangle out to 3,3 left 8192 of 65536 pixels) */
static id device;                       /* the one device */
static unsigned int accel;
static CFStringRef name;

static void
say(const char *t)
{
	sg_log(dev.conn ? &dev : 0, t);
}

/* what the window server's first full-screen frames, and a few later ones, are made of: a line a draw, pixels read back when done */
/* these frames' draws go to the log; and the next 3 whenever what /private/var/sweet-trace says changes (backboardd may not rename it) */
static int trace_left;
static void
trace_asked(uint32_t frame)
{
	static char last[16];
	char now[16] = { 0 };
	if (trace_left > 0) {
		trace_left--;
		return;
	}
	if (frame % 4 != 1) {
		return;
	}
	int fd = open("/private/var/sweet-trace", 0);
	if (fd >= 0) {
		int differ = 0;
		if (read(fd, now, sizeof(now) - 1) > 0) {
			for (unsigned i = 0; i < sizeof(now); i++) {
				differ |= now[i] != last[i];
			}
		}
		if (differ) {
			memcpy(last, now, sizeof(now));
			trace_left = frame == 1 ? 0 : 3;        /* what was there before the start: old */
		}
		close(fd);
	}
}
static int tracing(uint32_t frame) { return frame == 2 || frame % 1000 == 0 || trace_left > 0; }
static uint32_t frames;
/* where the window server's time goes, over 100 command buffers: encoding, the commit call, commit to done; ns */
static uint64_t t_enc, t_commit, t_done;
static uint32_t t_n, t_draws, t_dwords, t_bos;
static int window;      /* this is the window server, not an app (0308) */
static int lenient;     /* the window server and apps: a refused draw is left out, the rest of the frame is drawn */
#define BB_FLAG "/private/var/sweet-shaders/backboardd-once"
extern int rename(const char *, const char *);
extern int fsync(int);
extern uint64_t dispatch_time(uint64_t, int64_t);
extern void dispatch_after_f(uint64_t, id, void *, void (*)(void *));
extern long pwrite(int, const void *, unsigned long, long);
extern int kill(int, int);
extern int getpid(void);
extern int sysctlbyname(const char *, void *, size_t *, void *, size_t);

/*
 * May the window server draw with Metal? The kernel has said yes already
 * (boot-arg sweetgpuwin=1, or HakiosGPU does not open). One record on the
 * card: the boot it was written in, whether Metal lasted HEALTHY_NS there,
 * and how many boots in a row before did not.
 *   first start in a boot: Metal
 *   another start in the same boot: the one before died. Metal again if it
 *     had lasted HEALTHY_NS, twice a boot at most, else the CPU until the
 *     next boot (it cannot draw blurs: black backgrounds)
 *   MAX_BAD boots in a row that did not last: the CPU until "bb"
 *   the record cannot be read or written: the CPU
 * The one-time flag of go file "bb" starts afresh.
 */
#define WS_STATE "/private/var/sweet-shaders/window-server"
#define HEALTHY_NS 60000000000ll
#define MAX_BAD 2
#define MAX_AGAIN 2
struct ws_state { char magic[8], session[40]; uint32_t healthy, bad, again, pad; };
static struct ws_state ws;
static void ws_lasted(void *);
static uint32_t ws_fails;       /* command buffers in a row that the GPU did not do */

static int
ws_write(void)
{
	int f = open(WS_STATE, 0x202 /* O_RDWR | O_CREAT */, 0666);
	if (f < 0) {
		return -1;
	}
	int r = pwrite(f, &ws, sizeof(ws), 0) == (long)sizeof(ws) && fsync(f) == 0 ? 0 : -1;    /* now: the phone may stop next */
	close(f);
	return r;
}

static BOOL
ws_allowed(void)
{
	static int asked;
	char t[160];
	struct ws_state old;
	size_t len = sizeof(ws.session) - 1;
	if (asked++) {
		return 0;
	}
	memset(&old, 0, sizeof(old));
	memset(&ws, 0, sizeof(ws));
	memcpy(ws.magic, "sweetws1", 8);
	if (sysctlbyname("kern.bootsessionuuid", ws.session, &len, 0, 0) || ws.session[0] == 0) {
		say("SweetMetal: window server: no boot session: CPU");
		return 0;
	}
	int f = open(WS_STATE, 0);
	if (f >= 0) {
		if (read(f, &old, sizeof(old)) != (long)sizeof(old) || strncmp(old.magic, "sweetws1", 8)) {
			memset(&old, 0, sizeof(old));
		}
		close(f);
	}
	const char *why = "first start in this boot";
	BOOL yes = 1;
	if (rename(BB_FLAG, BB_FLAG ".used") == 0) {
		why = "asked for";
	} else if (strncmp(old.session, ws.session, sizeof(ws.session)) == 0) {
		ws.again = old.again + 1;
		yes = old.healthy && ws.again <= MAX_AGAIN;
		why = yes ? "it ended in this boot, but had lasted" : "it ended in this boot already";
	} else if (old.session[0]) {
		ws.bad = old.healthy ? 0 : old.bad + 1;
		if (ws.bad >= MAX_BAD) {
			why = "it did not last in the boots before";
			yes = 0;
		}
	}
	if (yes && ws_write()) {
		why = "its record cannot be written";
		yes = 0;
	}
	snprintf(t, sizeof(t), "SweetMetal: window server: %s (%s; short boots before: %u)", yes ? "Metal" : "CPU", why, ws.bad);
	say(t);
	if (yes) {
		dispatch_after_f(dispatch_time(0, HEALTHY_NS), dispatch_queue_create("sweetmetal.lasted", 0), 0, ws_lasted);
	}
	return yes;
}

/*
 * Which apps may have the device: their process names in this file, separated
 * by white space, or "*" for all. No file: none. Kernel 0302-0308 keep an
 * app's GPU work in its own memory; what SweetMetal cannot draw yet is the
 * reason to go one app at a time.
 */
#define APPS_FILE "/private/var/sweet-metal-apps"
static BOOL
app_allowed(void)
{
	char b[1024];
	const char *me = getprogname();
	size_t len = strlen(me);
	int f = open(APPS_FILE, 0);
	if (f < 0) {
		return 0;
	}
	long n = read(f, b, sizeof(b));
	close(f);
	for (long i = 0; i < n;) {
		long e = i;
		while (e < n && (unsigned char)b[e] > ' ') {
			e++;
		}
		if ((e - i == 1 && b[i] == '*') || (len > 0 && e - i == (long)len && strncmp(b + i, me, len) == 0)) {
			return 1;
		}
		i = e + 1;
	}
	return 0;
}

/* a timer, not a frame: a still screen draws nothing */
static void
ws_lasted(void *unused)
{
	(void)unused;
	if (ws_fails == 0) {
		ws.healthy = 1;
		ws.bad = 0;
		say(ws_write() ? "SweetMetal: window server: record not written" : "SweetMetal: window server: Metal lasted a minute");
	}
}

/* after each command buffer (one queue) */
static void
ws_note(BOOL done)
{
	if (!window) {
		return;                 /* an app: its commands fail, it goes on */
	}
	if (done) {
		ws_fails = 0;
	} else if (++ws_fails >= 3) {
		/* a GPU that stopped: the next start draws with the CPU */
		say("SweetMetal: window server: the GPU does not answer: ending, the next start uses the CPU");
		kill(getpid(), 9);
	}
}

/* --- answers for what nothing implements --- */
static Protocol *protos[40];
static int nprotos;

/* zero answers by return type (AArch64: x0, s0, d0, x0+x1, or the memory x8 points at) */
static uint64_t zero_x(void) { return 0; }
static float zero_f(void) { return 0; }
static double zero_d(void) { return 0; }
struct z16 { uint64_t a[2]; };
struct z24 { uint64_t a[3]; };
struct z32 { uint64_t a[4]; };
struct z48 { uint64_t a[6]; };
static struct z16 zero_16(void) { struct z16 z = { { 0 } }; return z; }
static struct z24 zero_24(void) { struct z24 z = { { 0 } }; return z; }
static struct z32 zero_32(void) { struct z32 z = { { 0 } }; return z; }
static struct z48 zero_48(void) { struct z48 z = { { 0 } }; return z; }

/*
 * As hakios-metal does (MIT; it forwards through NSInvocation): a method
 * of the declared protocols that is missing would end the process
 * ("unrecognized selector": -featureProfile was the first, boot 252), so
 * it is answered with zero of its return type, read from the protocol, and
 * logged once (the method is added to CLS). What each should really answer
 * is learned from this log, one message at a time.
 */
static BOOL
resolve_zero(Class cls, const char *who, SEL asked)
{
	char t[120];
	const char *types = 0;
	for (int i = 0; i < nprotos && types == 0; i++) {
		for (int req = 1; req >= 0 && types == 0; req--) {
			types = protocol_getMethodDescription(protos[i], asked, (BOOL)req, 1).types;
		}
	}
	unsigned long size = 0, align = 0;
	IMP imp = 0;
	if (types) {
		const char *r = types;
		while (*r == 'r' || *r == 'n' || *r == 'N' || *r == 'o' || *r == 'O' || *r == 'R' || *r == 'V') {
			r++;    /* type qualifiers */
		}
		if (*r == 'f') {
			imp = (IMP)zero_f;
		} else if (*r == 'd') {
			imp = (IMP)zero_d;
		} else if (*r == '{') {
			NSGetSizeAndAlignment(r, &size, &align);
			imp = size <= 16 ? (IMP)zero_16 : size == 24 ? (IMP)zero_24 : size == 32 ? (IMP)zero_32 : size == 48 ? (IMP)zero_48 : 0;
		} else {
			imp = (IMP)zero_x;      /* integers, pointers, objects, BOOL, void */
		}
	}
	if (!types) {
		/* accounting setters and capability questions no protocol declares: taken, answered no */
		const char *n = sel_getName(asked);
		if ((n[0] == 's' && n[1] == 'e' && n[2] == 't') || (n[0] == 's' && n[1] == 'u' && n[2] == 'p' && n[3] == 'p')) {
			imp = (IMP)zero_x;
		}
	}
	snprintf(t, sizeof(t), "SweetMetal: %s asked, not implemented: -%s (%.24s)%s", who, sel_getName(asked),
	    types ? types : "not in the protocols", imp ? ": zero" : "");
	say(t);
	return imp ? class_addMethod(cls, asked, imp, types ? types : "Q@:") : 0;
}

/* --- the objects --- */
@interface SweetObject : NSObject
@end
@implementation SweetObject
- (id)device
{
	return device;
}
- (id)label
{
	return (id)0;
}
- (void)setLabel:(id)l
{
	(void)l;
}
+ (BOOL)resolveInstanceMethod:(SEL)asked
{
	return resolve_zero((Class)self, "object", asked);
}
@end

@interface SweetMetalBuffer : SweetObject {
@public
	struct sg_buffer b;
	uint64_t length;
}
@end
@implementation SweetMetalBuffer
- (void *)contents { return (void *)b.cpu; }
- (uint64_t)length { return length; }
- (uint64_t)gpuAddress { return b.gpu; }
- (uint64_t)allocatedSize { return b.size; }
- (uint64_t)resourceOptions { return 0; }       /* MTLResourceStorageModeShared */
- (uint64_t)storageMode { return 0; }
- (uint64_t)cpuCacheMode { return 0; }
- (uint64_t)hazardTrackingMode { return 0; }
- (void)didModifyRange:(NSRange)r { (void)r; }  /* shared memory; the kernel cleans it at submit */
- (void)dealloc
{
	sg_buffer_free(&dev, &b);       /* waits in the kernel if a submission still uses it */
	[super dealloc];
}
@end

/* a render pipeline: its colour attachment 0 blending (sg_blend_control, 0 none) */
@interface SweetMetalRPipe : SweetObject {
@public
	char name[72];          /* the descriptor's label, for the trace */
	uint32_t blend;
	uint32_t mask, masked;  /* colour write mask (sg_raster's bits), if the descriptor gave one */
}
@end
@implementation SweetMetalRPipe
@end
@interface SweetMetalPipelineVC : SweetMetalRPipe
@end
@implementation SweetMetalPipelineVC
@end
/* "sweet.texture": float4 position + float4 (u, v, -, -) a vertex; colour = fragment texture 0, nearest */
@interface SweetMetalPipelineTex : SweetMetalRPipe
@end
@implementation SweetMetalPipelineTex
@end

/* a sampler: its hardware words (swc_sampler_state), made once */
@interface SweetMetalSampler : SweetObject {
@public
	struct swc_sampler s;
}
@end
@implementation SweetMetalSampler
@end

/*
 * Compiled shaders (swcomp: AIR -> ir3, on the device). A library holds the
 * .metallib's bytes; a function is a name in it; a render pipeline with a
 * vertex and a fragment function of ours compiles both and keeps the
 * pipeline's vertex descriptor.
 */
static id make(Class c);
@interface SweetMetalLibrary : SweetObject {
@public
	void *bytes;
	size_t size;
}
@end
@interface SweetMetalFunction : SweetObject {
@public
	SweetMetalLibrary *lib;
	char fname[128];
	int type;               /* MTLFunctionType: 1 vertex, 2 fragment, 3 kernel */
	int specialized;        /* made with constant values */
	unsigned nfc;
	struct swc_constant *fc;        /* the function constants supplied */
}
@end

/* an NSError (CFError is toll-free) in Metal's library domain, and the log line */
static id
metal_error(const char *text)
{
	const void *k = kCFErrorLocalizedDescriptionKey, *v = CFStringCreateWithCString(0, text, 0x08000100);
	const void *info = CFDictionaryCreate(0, &k, &v, 1, kCFTypeDictionaryKeyCallBacks, kCFTypeDictionaryValueCallBacks);
	say(text);
	return (id)CFErrorCreate(0, CFStringCreateWithCString(0, "MTLLibraryErrorDomain", 0x08000100), 3 /* CompileFailure */, info);
}

/* a function constant's MTLDataType and size, from the type name in the module ("bool", "uchar3", "float4") */
static uint32_t
constant_type(const char *t, uint32_t *bytes)
{
	static const struct { const char *name; uint32_t type, size; } ty[] = {
		{ "float", 3, 4 }, { "half", 16, 2 }, { "int", 29, 4 }, { "uint", 33, 4 }, { "short", 37, 2 }, { "ushort", 41, 2 },
		{ "char", 45, 1 }, { "uchar", 49, 1 }, { "bool", 53, 1 },
	};
	for (unsigned i = 0; i < sizeof(ty) / sizeof(ty[0]); i++) {
		const char *a = ty[i].name, *b = t;
		while (*a && *a == *b) {
			a++;
			b++;
		}
		if (*a) {
			continue;
		}
		uint32_t n = *b == 0 ? 1 : b[1] == 0 && *b >= '2' && *b <= '4' ? (uint32_t)(*b - '0') : 0;
		if (n) {
			*bytes = ty[i].size * n;
			return ty[i].type + n - 1;
		}
	}
	return 0;
}

/* Metal's own MTLFunctionConstant for a declaration (what its value table is asked with) */
static id
constant_key(const struct swc_constant_decl *d, uint32_t type)
{
	id k = MSG(id)(objc_getClass("MTLFunctionConstantInternal"), sel_registerName("alloc"));
	id name = (id)CFStringCreateWithCString(0, d->name, 0x08000100);
	k = k ? MSG(id, id, uint64_t, uint64_t, BOOL)(k, sel_registerName("initWithName:type:index:required:"), name, (uint64_t)type,
	    (uint64_t)d->index, (BOOL)d->required) : 0;
	MSG(void)(name, sel_registerName("release"));
	return k;
}
@implementation SweetMetalFunction
- (void)dealloc
{
	free(fc);
	[(id)lib release];
	[super dealloc];
}
- (id)name { return [(id)CFStringCreateWithCString(0, fname, 0x08000100) autorelease]; }
- (uint64_t)functionType { return (uint64_t)type; }
/* NSDictionary: name -> MTLFunctionConstant */
- (id)functionConstantsDictionary
{
	struct swc_constant_decl *d = 0;
	const void **kv = 0;
	int nd = swc_function_constants(lib->bytes, lib->size, fname, 0, 0), n = 0;
	if (nd > 0) {
		d = malloc((size_t)nd * sizeof(*d));
		kv = malloc((size_t)nd * 2 * sizeof(*kv));
	}
	if (d && kv) {
		swc_function_constants(lib->bytes, lib->size, fname, d, nd);
		for (int i = 0; i < nd; i++) {
			uint32_t len, dt = constant_type(d[i].type, &len);
			id k = dt ? constant_key(&d[i], dt) : 0;
			if (k) {
				kv[n] = CFStringCreateWithCString(0, d[i].name, 0x08000100);
				kv[nd + n++] = k;
			}
		}
	}
	id r = (id)CFDictionaryCreate(0, kv, kv ? kv + nd : 0, n, kCFTypeDictionaryKeyCallBacks, kCFTypeDictionaryValueCallBacks);
	for (int i = 0; i < n; i++) {
		MSG(void)((id)kv[i], sel_registerName("release"));
		MSG(void)((id)kv[nd + i], sel_registerName("release"));
	}
	free(d);
	free(kv);
	return MSG(id)(r, sel_registerName("autorelease"));
}
@end
@implementation SweetMetalLibrary
- (void)dealloc
{
	free(bytes);
	[super dealloc];
}
- (id)newFunctionWithName:(id)n
{
	char t[128] = "";
	if (!n || !CFStringGetCString((CFStringRef)n, t, sizeof(t), 0x08000100)) {
		return (id)0;
	}
	int ty = swc_library_function_type(bytes, size, t);
	if (ty < 0) {
		return (id)0;
	}
	SweetMetalFunction *f = make([SweetMetalFunction class]);
	f->lib = self;
	MSG(void)(self, sel_registerName("retain"));   /* the function reads the library's bytes when it compiles */
	snprintf(f->fname, sizeof(f->fname), "%s", t);
	f->type = ty == 0 ? 1 : ty == 1 ? 2 : ty == 2 ? 3 : 0;
	return f;
}
/*
 * Function constants. The module lists what it declares (index, type, name,
 * required); Metal's MTLFunctionConstantValues answers for each one, by index
 * or by name, with -constantValueWithFunctionConstant: (a pointer to the
 * value's bytes, or 0 when the caller set none; boot 303's class dump).
 */
- (id)newFunctionWithName:(id)n constantValues:(id)v error:(id *)err
{
	if (err) {
		*err = (id)0;
	}
	SweetMetalFunction *f = (SweetMetalFunction *)[self newFunctionWithName:n];
	if (!f) {
		id e = metal_error("SweetMetal: no such function");
		if (err) {
			*err = e;
		}
		return (id)0;
	}
	f->specialized = 1;
	char t[200] = "";
	struct swc_constant_decl *d = 0;
	int nd = swc_function_constants(bytes, size, f->fname, 0, 0);
	if (nd > 0) {
		d = malloc((size_t)nd * sizeof(*d));
		f->fc = malloc((size_t)nd * sizeof(*f->fc));
		if (!d || !f->fc) {
			snprintf(t, sizeof(t), "SweetMetal: %s: no memory for constants", f->fname);
			nd = 0;
		} else {
			swc_function_constants(bytes, size, f->fname, d, nd);
		}
	}
	for (int i = 0; i < nd && !t[0]; i++) {
		uint32_t len = 0, type = constant_type(d[i].type, &len);
		if (!type) {
			snprintf(t, sizeof(t), "SweetMetal: %s: constant %s has type %s: not served", f->fname, d[i].name, d[i].type);
			break;
		}
		id k = v ? constant_key(&d[i], type) : 0;
		const unsigned char *p = k ? MSG(const void *, id)(v, sel_registerName("constantValueWithFunctionConstant:"), k) : 0;
		if (p) {
			struct swc_constant *c = &f->fc[f->nfc++];
			c->index = d[i].index;
			c->bits = c->more[0] = c->more[1] = c->more[2] = 0;
			for (uint32_t j = 0; j < len; j++) {
				uint64_t x = type >= 53 ? p[j] != 0 : p[j];
				*(j < 8 ? &c->bits : &c->more[j / 8 - 1]) |= x << (j % 8 * 8);
			}
		} else if (d[i].required) {
			snprintf(t, sizeof(t), "SweetMetal: %s: required constant %s (%u) has no value", f->fname, d[i].name, d[i].index);
		}
		if (k) {
			MSG(void)(k, sel_registerName("release"));
		}
	}
	if (d) {
		free(d);
	}
	if (t[0]) {
		id e = metal_error(t);
		if (err) {
			*err = e;
		}
		MSG(void)(f, sel_registerName("release"));
		return (id)0;
	}
	if (nd > 0) {
		snprintf(t, sizeof(t), "SweetMetal: %s: %u of %d constants supplied", f->fname, f->nfc, nd);
		say(t);
	}
	return f;
}
- (id)newFunctionWithName:(id)n constantValues:(id)v pipelineLibrary:(id)p error:(id *)err
{
	(void)p;                /* Apple's precompiled pipelines are for its own GPUs */
	return [self newFunctionWithName:n constantValues:v error:err];
}
- (void)newFunctionWithName:(id)n constantValues:(id)v completionHandler:(void (^)(id, id))done
{
	id e = 0;
	id f = [self newFunctionWithName:n constantValues:v error:&e];
	if (done) {
		done(f, e);
	}
}
/* MTLFunctionDescriptor: name, constantValues */
- (id)newFunctionWithDescriptor:(id)fd error:(id *)err
{
	if (err) {
		*err = (id)0;
	}
	if (!fd) {
		return (id)0;
	}
	id n = MSG(id)(fd, sel_registerName("name")), v = MSG(id)(fd, sel_registerName("constantValues"));
	return v ? [self newFunctionWithName:n constantValues:v error:err] : [self newFunctionWithName:n];
}
@end

struct sweet_vattr { uint32_t format, offset, buffer; };
@interface SweetMetalPipelineC : SweetMetalRPipe {
@public
	struct swc_shader *vs, *fs;
	uint32_t clean;         /* SG_UNCHANGED once a commit has used the code */
	struct sg_buffer vcode, fcode;
	struct sweet_vattr attr[16];            /* by [[attribute(n)]]; format 0: none */
	uint32_t stride[31], step[31], rate[31];        /* a layout's stride, MTLVertexStepFunction, instances per step */
}
@end
@implementation SweetMetalPipelineC
- (void)dealloc
{
	if (vs) {
		swc_shader_free(vs);
	}
	if (fs) {
		swc_shader_free(fs);
	}
	sg_buffer_free(&dev, &vcode);
	sg_buffer_free(&dev, &fcode);
	[super dealloc];
}
@end

@interface SweetMetalPipeline : SweetObject {
@public
	struct sg_kernel k;
}
@end
@implementation SweetMetalPipeline
- (uint64_t)maxTotalThreadsPerThreadgroup { return 1024; }
- (uint64_t)threadExecutionWidth { return 64; }
- (uint64_t)staticThreadgroupMemoryLength { return 0; }
@end

@interface SweetMetalCommandQueue : SweetObject
@end

@interface SweetMetalTexture : SweetObject {
@public
	struct sg_buffer b;
	uint32_t width, height, pitch, format;
	uint32_t base;          /* where the pixels start in b (an IOSurface's offset) */
	uint32_t cpp;           /* bytes a pixel */
	uint32_t dirty;         /* the CPU wrote it since a commit used it (a view: see its parent) */
	uint32_t type;          /* MTLTextureType: 0 1D, 2 2D, 7 3D */
	uint32_t depth, layer;  /* 3D, array, cube: slices, bytes a slice; else 0 */
	uint32_t levels;        /* mipmap levels in b, one after the other; 0: one */
	uint32_t samples;       /* what -sampleCount says: a multisample texture has one sample here (no antialiasing) */
	uint32_t rows, soff, spitch;    /* depth formats: rows laid out, the stencil plane (spitch 0: none) */
	int shared;             /* an IOSurface's memory: the handle is shared by every texture of the surface */
	void *surface;          /* the IOSurface, held; 0 when made from an ID alone */
	uint32_t from, seed;    /* the surface's row bytes when the GPU cannot take them: b is a copy as of that seed; else 0 */
	volatile uint32_t written;      /* that copy is drawn into by a command buffer not yet committed */
	volatile uint32_t pending;      /* committed ones that will write_back() to the surface: until then the copy is newer */
	uint32_t loaded;                /* the surface was read once (its seed starts at 0: not a sign of that) */
	SweetMetalTexture *parent;      /* a view: its pixels are the parent's */
}
@end

/* the kernel gives one handle per surface: closed with its last texture */
static os_unfair_lock surf_lock;
static struct { uint32_t handle, refs; } surfs[64];
static void
surf_ref(uint32_t h)
{
	int at = -1;
	for (int i = 0; i < 64; i++) {
		if (surfs[i].refs && surfs[i].handle == h) {
			surfs[i].refs++;
			return;
		}
		if (surfs[i].refs == 0 && at < 0) {
			at = i;
		}
	}
	if (at >= 0) {
		surfs[at].handle = h;
		surfs[at].refs = 1;
	}
}
static int      /* 1: that was the last one */
surf_unref(uint32_t h)
{
	for (int i = 0; i < 64; i++) {
		if (surfs[i].refs && surfs[i].handle == h) {
			return --surfs[i].refs == 0;
		}
	}
	return 0;               /* the table was full: the handle stays */
}

/*
 * The textures with a copy of a surface (from): one a surface, others of it
 * are views of the first. With a copy each, the window server drew a still
 * picture into one and showed another, older one (boot 407: App Library).
 */
static SweetMetalTexture *copies[128];

/* where level L of a texture of these sizes starts, in bytes (swcomp.h swc_texture.levels) */
static uint64_t
level_at(uint32_t pitch, uint32_t height, uint32_t l)
{
	uint64_t at = 0;
	for (uint32_t i = 0; i < l; i++) {
		at += (uint64_t)(((pitch >> i) + 63) & ~63u) * (height >> i ? height >> i : 1);
	}
	return at;
}
extern BOOL objc_msgSend_try(id, SEL) __asm("_objc_msgSend");

@implementation SweetMetalTexture
- (void)dealloc
{
	if (from) {
		os_unfair_lock_lock(&surf_lock);
		for (int i = 0; i < 128; i++) {
			if (copies[i] == self) {
				copies[i] = 0;
			}
		}
		os_unfair_lock_unlock(&surf_lock);
	}
	if (parent) {
		[parent release];
	} else if (shared) {
		os_unfair_lock_lock(&surf_lock);
		if (surf_unref(b.handle)) {
			sg_buffer_free(&dev, &b);
		}
		os_unfair_lock_unlock(&surf_lock);
	} else {
		sg_buffer_free(&dev, &b);
	}
	if (surface) {
		[(id)surface release];
	}
	[super dealloc];
}
- (void *)iosurface { return parent ? parent->surface : surface; }
- (uint64_t)iosurfacePlane { return 0; }
- (id)parentTexture { return parent; }
- (id)newTextureViewWithPixelFormat:(uint64_t)f textureType:(uint64_t)ty levels:(NSRange)lv slices:(NSRange)sl
{
	uint64_t have = type != 7 && depth ? depth : 1;
	uint64_t nl = levels ? levels : 1;
	if (lv.location >= nl || lv.length == 0 || sl.length == 0 || sl.location >= have || sl.length > have - sl.location) {
		say("SweetMetal: view of a level or of slices that are not there: refused");
		return (id)0;
	}
	SweetMetalTexture *v = (SweetMetalTexture *)[self newTextureViewWithPixelFormat:f];
	if (v && nl > 1) {
		uint32_t l = (uint32_t)lv.location;
		v->base += (uint32_t)level_at(pitch, height, l);
		v->width = width >> l ? width >> l : 1;
		v->height = height >> l ? height >> l : 1;
		v->pitch = ((pitch >> l) + 63) & ~63u;
		v->levels = (uint32_t)(lv.length < nl - l ? lv.length : nl - l);
	}
	if (v && type != 7) {
		v->base += (uint32_t)sl.location * layer;
		v->type = (uint32_t)ty;
		v->depth = ty == 3 || ty == 5 ? (uint32_t)sl.length : 0;
		v->layer = v->depth ? layer : 0;
	}
	return v;
}
- (id)newTextureViewWithPixelFormat:(uint64_t)f textureType:(uint64_t)ty levels:(NSRange)lv slices:(NSRange)sl swizzle:(uint32_t)sw
{
	if (sw != 0x05040302u) {        /* MTLTextureSwizzleChannels: red, green, blue, alpha */
		say("SweetMetal: view with another component order: served without it");
	}
	return [self newTextureViewWithPixelFormat:f textureType:ty levels:lv slices:sl];
}
- (id)newTextureViewWithPixelFormat:(uint64_t)f
{
	uint32_t c = swc_texture_format((uint32_t)f);
	if (c != cpp) {
		char t[120];
		snprintf(t, sizeof(t), "SweetMetal: view of format %u as %llu: refused", format, (unsigned long long)f);
		say(t);
		return (id)0;
	}
	SweetMetalTexture *v = class_createInstance([SweetMetalTexture class], 0);
	v->b = b;
	v->width = width;
	v->height = height;
	v->pitch = pitch;
	v->base = base;
	v->cpp = cpp;
	v->type = type;
	v->depth = depth;
	v->layer = layer;
	v->levels = levels;
	v->samples = samples;
	v->rows = rows;
	v->soff = soff;
	v->spitch = spitch;
	v->format = (uint32_t)f;
	v->parent = [(parent ? parent : self) retain];
	return v;
}
- (uint64_t)width { return width; }
- (uint64_t)height { return height; }
- (uint64_t)depth { return depth && type == 7 ? depth : 1; }
- (uint64_t)pixelFormat { return format; }
- (uint64_t)textureType { return type; }
- (uint64_t)mipmapLevelCount { return levels ? levels : 1; }
- (uint64_t)sampleCount { return samples ? samples : 1; }
- (uint64_t)arrayLength { return type == 3 ? depth : 1; }
- (uint64_t)storageMode { return 0; }
- (uint64_t)usage { return 7; }
- (void)getBytes:(void *)out bytesPerRow:(uint64_t)bpr bytesPerImage:(uint64_t)bpi fromRegion:(MTLRegion)r mipmapLevel:(uint64_t)l
    slice:(uint64_t)sl
{
	uint32_t b0 = base;
	if (l || sl >= (type != 7 && depth ? depth : 1)) {
		return;
	}
	if (type != 7) {
		base = b0 + (uint32_t)sl * layer;
		[self getBytes:out bytesPerRow:bpr fromRegion:r mipmapLevel:l];
		base = b0;
		return;
	}
	for (uint64_t z = 0; z < r.size.depth && r.origin.z + z < (depth ? depth : 1); z++) {
		base = b0 + (uint32_t)(r.origin.z + z) * layer;
		[self getBytes:(char *)out + z * bpi bytesPerRow:bpr fromRegion:r mipmapLevel:l];
	}
	base = b0;
}
- (void)getBytes:(void *)out bytesPerRow:(uint64_t)bpr fromRegion:(MTLRegion)r mipmapLevel:(uint64_t)l
{
	if (l && l < levels) {
		id v = [self sweetLevel:l];
		[v getBytes:out bytesPerRow:bpr fromRegion:r mipmapLevel:0];
		return;
	}
	(void)l;
	if (!b.cpu && sg_buffer_map(&dev, &b)) {
		return;
	}
	sg_buffer_read(&dev, &b);
	for (uint64_t y = 0; y < r.size.height && r.origin.y + y < height; y++) {
		const volatile unsigned char *src = (const volatile unsigned char *)b.cpu + base + (r.origin.y + y) * pitch + r.origin.x * cpp;
		unsigned char *dst = (unsigned char *)out + y * bpr;
		for (uint64_t i = 0; i < r.size.width * cpp && r.origin.x * cpp + i < (uint64_t)width * cpp; i++) {
			dst[i] = src[i];
		}
	}
}
- (void)replaceRegion:(MTLRegion)r mipmapLevel:(uint64_t)l slice:(uint64_t)sl withBytes:(const void *)in
    bytesPerRow:(uint64_t)bpr bytesPerImage:(uint64_t)bpi
{
	uint32_t b0 = base;
	if (sl >= (type != 7 && depth ? depth : 1)) {
		return;
	}
	if (type != 7) {
		base = b0 + (uint32_t)sl * layer;
		[self replaceRegion:r mipmapLevel:l withBytes:in bytesPerRow:bpr];
		base = b0;
		return;
	}
	for (uint64_t z = 0; z < r.size.depth && r.origin.z + z < depth; z++) {
		base = b0 + (uint32_t)(r.origin.z + z) * layer;         /* one slice at a time (nobody else fills it meanwhile) */
		[self replaceRegion:r mipmapLevel:l withBytes:(const char *)in + z * bpi bytesPerRow:bpr];
	}
	base = b0;
}
/* one level as a texture of its own, autoreleased */
- (id)sweetLevel:(uint64_t)l
{
	const NSRange lv = { l, 1 }, sl = { 0, 1 };
	return [[self newTextureViewWithPixelFormat:format textureType:type levels:lv slices:sl] autorelease];
}
- (void)replaceRegion:(MTLRegion)r mipmapLevel:(uint64_t)l withBytes:(const void *)in bytesPerRow:(uint64_t)bpr
{
	if (l && l < levels) {
		id v = [self sweetLevel:l];
		[v replaceRegion:r mipmapLevel:0 withBytes:in bytesPerRow:bpr];
		return;
	}
	if (l || (!b.cpu && sg_buffer_map(&dev, &b))) {         /* one level only */
		return;
	}
	(parent ? parent : self)->dirty = 1;
	for (uint64_t y = 0; y < r.size.height && r.origin.y + y < height; y++) {
		volatile unsigned char *dst = (volatile unsigned char *)b.cpu + base + (r.origin.y + y) * pitch + r.origin.x * cpp;
		const unsigned char *src = (const unsigned char *)in + y * bpr;
		for (uint64_t i = 0; i < r.size.width * cpp && r.origin.x * cpp + i < (uint64_t)width * cpp; i++) {
			dst[i] = src[i];
		}
	}
}
@end

@interface SweetMetalCommandBuffer : SweetObject {
@public
	BOOL refused;           /* the kernel did not take it */
	struct sg_cmdbuf cb;
	struct sg_buffer upload;        /* -setVertexBytes: data, bump-allocated */
	uint64_t used;
	volatile uint64_t status;       /* MTLCommandBufferStatus: 0 not enqueued, 2 committed, 4 completed, 5 error */
	int ok;
	id *kept;               /* what it uses, held until it is done */
	unsigned nkept, capkept;
	SweetMetalTexture *back[8];     /* copies of surfaces drawn into, for write_back (kept) */
	unsigned nback;
	SweetMetalTexture *shown;       /* tracing: the full-screen target to read back */
	uint32_t frame;
	uint64_t t0, t1, t2;    /* made, committed, done */
	void *done;             /* dispatch group: left when the handlers have run */
	void *handlers[16];     /* completed handlers (blocks) */
	unsigned nhandlers;
}
@end

/* the memory of finished command buffers, for the next ones */
#define CB_STREAM (1u << 20)
#define CB_UPLOAD (256u << 10)
static os_unfair_lock pool_lock, enc_lock, comp_lock;
static struct { struct sg_buffer stream, upload; } pool[6];
static unsigned npool;
static void *done_queue;

static void
keep(SweetMetalCommandBuffer *cb, id o)
{
	if (!o) {
		return;
	}
	for (unsigned i = cb->nkept, k = 0; i > 0 && k < 24; k++) {
		if (cb->kept[--i] == o) {
			return;
		}
	}
	if (cb->nkept == cb->capkept) {
		unsigned c = cb->capkept ? cb->capkept * 2 : 64;
		id *n = realloc(cb->kept, c * sizeof(id));
		if (!n) {
			cb->ok = 0;
			return;
		}
		cb->kept = n;
		cb->capkept = c;
	}
	cb->kept[cb->nkept++] = [o retain];
}
static void
unkeep(SweetMetalCommandBuffer *cb)
{
	for (unsigned i = 0; i < cb->nkept; i++) {
		[cb->kept[i] release];
	}
	cb->nkept = 0;
}
/* the first of what happens to copies of full-size surfaces, for the log */
static void
copy_note(SweetMetalTexture *t, const char *what, uint32_t seed)
{
	static volatile int32_t told;
	char m[140];
	if (t->height < 1000 || __sync_fetch_and_add(&told, 1) >= 200) {
		return;
	}
	snprintf(m, sizeof(m), "SweetMetal: copy of surface %u %ux%u rows %u at %#llx: %s, seed %u, had %u", IOSurfaceGetID(t->surface), t->width,
	    t->height, t->from ? t->from : t->pitch, (unsigned long long)(t->b.gpu + t->base), what, seed, t->seed);
	say(m);
}
/* a copy and its surface: one goes to the other at a time */
static os_unfair_lock copy_lock;

/* at commit: which copies this command buffer draws into */
static void
note_written(SweetMetalCommandBuffer *cb)
{
	for (unsigned i = 0; i < cb->nkept && cb->nback < 8; i++) {
		SweetMetalTexture *t = (SweetMetalTexture *)cb->kept[i];
		if (object_getClass((id)t) != (Class)[SweetMetalTexture class]) {
			continue;
		}
		t = t->parent ? t->parent : t;
		if (t->from && t->written) {
			__sync_fetch_and_add(&t->pending, 1);   /* first: refresh() must see one of the two */
			t->written = 0;
			cb->back[cb->nback++] = t;
		}
	}
}

/* what was drawn into the copies of surfaces (see refresh) to the surfaces themselves, before anybody hears that it is done */
static void
write_back(SweetMetalCommandBuffer *cb, int drawn)
{
	for (unsigned i = 0; i < cb->nback; i++) {
		SweetMetalTexture *t = cb->back[i];
		os_unfair_lock_lock(&copy_lock);
		if (!drawn) {
			;
		} else if ((!t->b.cpu && sg_buffer_map(&dev, &t->b)) || IOSurfaceLock(t->surface, 0, 0)) {
			say("SweetMetal: a surface drawn into through a copy: not written back");
		} else {
			sg_buffer_read(&dev, &t->b);
			char *out = IOSurfaceGetBaseAddress(t->surface);
			for (uint32_t y = 0; out && y < t->height; y++) {
				const volatile uint64_t *src = (const volatile uint64_t *)((char *)t->b.cpu + (uint64_t)y * t->pitch);
				uint64_t *dst = (uint64_t *)(out + (uint64_t)y * t->from);
				for (uint32_t k = 0; k < t->from / 8; k++) {
					dst[k] = src[k];
				}
			}
			IOSurfaceUnlock(t->surface, 0, 0);
			uint32_t seed = IOSurfaceGetSeed(t->surface);
			copy_note(t, "written back", seed);
			t->seed = seed;
			t->loaded = 1;
		}
		__sync_fetch_and_sub(&t->pending, 1);
		os_unfair_lock_unlock(&copy_lock);
	}
	cb->nback = 0;
}

/* on the completion queue: wait for the GPU, tell who asked */
static void
finish(void *p)
{
	SweetMetalCommandBuffer *cb = p;
	void *ap = objc_autoreleasePoolPush();
	if (cb->status == 2) {
		int r = sg_wait(&cb->cb, 2000000000ull);
		if (r) {
			char t[120];
			snprintf(t, sizeof(t), "SweetMetal: command buffer fence %u not done: %#x", cb->cb.fence, r);
			say(t);
		}
		cb->t2 = sg_now_ns();
		write_back(cb, r == 0);
		cb->status = r == 0 ? 4 : 5;
		if (lenient) {
			ws_note(r == 0);
		}
	} else if (lenient && cb->refused) {
		ws_note(0);
	}
	if (lenient && cb->t1) {
		t_done += sg_now_ns() - cb->t1;
		if (++t_n == 100) {
			char t[200];
			snprintf(t, sizeof(t), "SweetMetal: mean of 100: encode %llu us, commit %llu us, done after %llu us; %u draws, %u dwords, %u buffers",
			    (unsigned long long)t_enc / 100000, (unsigned long long)t_commit / 100000, (unsigned long long)t_done / 100000,
			    t_draws / 100, t_dwords / 100, t_bos / 100);
			say(t);
			t_enc = t_commit = t_done = 0;
			t_n = t_draws = t_dwords = t_bos = 0;
		}
	}
	if (cb->shown && (cb->shown->b.cpu || sg_buffer_map(&dev, &cb->shown->b) == 0)) {
		SweetMetalTexture *x = cb->shown;
		sg_buffer_read(&dev, &x->b);
		char t[200];
		int n = snprintf(t, sizeof(t), "SweetMetal: frame %u done, status %d:", cb->frame, (int)cb->status);
		for (int i = 0; i < 8; i++) {
			uint32_t px = x->width / 2 + (i % 4) * 9, py = x->height * (i + 1) / 8 - 10;
			n += snprintf(t + n, sizeof(t) - n, " %08x", *(volatile uint32_t *)((volatile char *)x->b.cpu + x->base + py * x->pitch + px * 4));
		}
		say(t);
	}
	for (unsigned i = 0; i < cb->nhandlers; i++) {
		((void (^)(id))cb->handlers[i])(cb);
		_Block_release(cb->handlers[i]);
	}
	cb->nhandlers = 0;
	unkeep(cb);
	dispatch_group_leave(cb->done);
	[cb release];
	objc_autoreleasePoolPop(ap);
}

@interface SweetMetalComputeEncoder : SweetObject {
@public
	SweetMetalCommandBuffer *owner;
	SweetMetalPipeline *pipe;
	uint32_t consts[16 * 4];        /* c0..c15: [[buffer(0..15)]] */
	uint32_t nvec4;
}
@end

static id
make(Class c)
{
	return class_createInstance(c, 0);
}

/* depth and stencil test: the registers' words (the compare functions and stencil operations have Metal's numbers) */
@interface SweetMetalDepthState : SweetObject {
@public
	uint32_t depth, stencil, mask, mask_bf;
}
@end
@implementation SweetMetalDepthState
@end

@interface SweetMetalRenderEncoder : SweetObject {
@public
	SweetMetalCommandBuffer *owner;
	SweetMetalTexture *target;
	uint32_t toff;          /* the slice drawn into: bytes from the target's start */
	SweetMetalTexture *resolve;     /* where endEncoding copies the target to */
	SweetMetalTexture *ztex;        /* depth and stencil, or 0 */
	SweetMetalDepthState *zstate;
	uint32_t zoff, sref, sref_bf;
	uint64_t cull, ccw;     /* MTLCullMode, MTLWinding */
	int nocolor;            /* a pass with depth alone */
	const struct sg_buffer *vb;
	uint64_t vboff;
	uint32_t color[16 * 4];
	uint32_t ncolor;
	int vcolor;             /* the vertex-colour pipeline */
	int textured;           /* the texture pipeline */
	int warm;               /* a compiled draw came before in this pass */
	uint32_t blend;         /* the pipeline's blending */
	id vtexs[SWC_TEXS], ftexs[SWC_TEXS];    /* [[texture(n)]] (SweetMetalTexture) */
	id vsamps[SWC_SAMPS], fsamps[SWC_SAMPS];        /* [[sampler(n)]] (SweetMetalSampler) */
	SweetMetalPipelineC *comp;      /* a pipeline of compiled shaders */
	struct sg_raster ras;
	const struct sg_buffer *vbuf[31], *fbuf[31];    /* [[buffer(n)]] bindings */
	uint64_t voff[31], foff[31];
}
+ (id)encoderFor:(SweetMetalCommandBuffer *)cb pass:(id)desc;
@end

@interface SweetMetalBlitEncoder : SweetObject {
@public
	SweetMetalCommandBuffer *owner;
}
@end

@implementation SweetMetalCommandQueue
- (id)commandBuffer
{
	SweetMetalCommandBuffer *b = make([SweetMetalCommandBuffer class]);
	b->done = dispatch_group_create();
	os_unfair_lock_lock(&pool_lock);
	int have = npool > 0;
	if (have) {
		npool--;
		b->cb.stream = pool[npool].stream;
		b->upload = pool[npool].upload;
	}
	os_unfair_lock_unlock(&pool_lock);
	if (have) {
		b->cb.dev = &dev;
		b->cb.cap = (uint32_t)(b->cb.stream.size / 4) - 16;
		sg_cmdbuf_reset(&b->cb);
	} else if (sg_cmdbuf_new(&dev, &b->cb, CB_STREAM) != 0 || sg_buffer_new(&dev, &b->upload, CB_UPLOAD) != 0) {
		say("SweetMetal: no memory for a command buffer");
		[b release];
		return (id)0;
	}
	b->cb.border = &border;
	b->ok = 1;
	sg_use(&b->cb, &b->upload, SG_READ);
	b->t0 = sg_now_ns();
	return [b autorelease];
}
- (id)commandBufferWithUnretainedReferences
{
	return [self commandBuffer];
}
- (id)commandBufferWithDescriptor:(id)d
{
	(void)d;                /* references are always kept, errors never detailed */
	return [self commandBuffer];
}
@end

@implementation SweetMetalCommandBuffer
- (id)renderCommandEncoderWithDescriptor:(id)desc
{
	return [SweetMetalRenderEncoder encoderFor:self pass:desc];
}
- (id)computeCommandEncoder
{
	SweetMetalComputeEncoder *e = make([SweetMetalComputeEncoder class]);
	e->owner = [self retain];
	return [e autorelease];
}
- (id)computeCommandEncoderWithDispatchType:(uint64_t)t
{
	(void)t;        /* serial or concurrent: every dispatch waits for the one before (sg_dispatch) */
	return [self computeCommandEncoder];
}
- (void)enqueue
{
}
- (id)blitCommandEncoder
{
	SweetMetalBlitEncoder *e = make([SweetMetalBlitEncoder class]);
	e->owner = [self retain];
	return [e autorelease];
}
- (id)blitCommandEncoderWithDescriptor:(id)d
{
	(void)d;                /* only counter samples */
	return [self blitCommandEncoder];
}
- (void)commit
{
	if (status) {
		return;
	}
	uint64_t now = sg_now_ns();
	sg_use_first(&cb, &upload, used);
	if (lenient && cb.err == SG_ERR_ARGS) {
		say("SweetMetal: a draw with impossible values left out of the frame");
		cb.err = 0;
	}
	note_written(self);
	int r = ok ? sg_commit(&cb) : -1;
	refused = ok && r && !cb.err;   /* by the kernel, not by the encoder: only that speaks against the GPU (boot 391) */
	if (lenient) {
		t1 = sg_now_ns();
		t_enc += now - t0;
		t_commit += t1 - now;
		t_draws += cb.draws;
		t_dwords += cb.n;
		t_bos += cb.nbos;
	}
	if (r) {
		write_back(self, 0);
	}
	status = r == 0 ? 2 : 5;
	if (r) {
		char t[120];
		snprintf(t, sizeof(t), "SweetMetal: commit %#x (encoding error %d): %u draws, %u of %u dwords, %u buffers", r, cb.err, cb.draws,
		    cb.n, cb.cap, cb.nbos);
		say(t);
	}
	os_unfair_lock_lock(&pool_lock);
	if (!done_queue) {
		done_queue = dispatch_queue_create("sweetmetal.completion", 0);
	}
	os_unfair_lock_unlock(&pool_lock);
	dispatch_group_enter(done);
	[self retain];
	dispatch_async_f(done_queue, self, finish);
}
- (void)commitAndWaitUntilSubmitted
{
	[self commit];          /* the submission is made in -commit */
}
- (void)addCompletedHandler:(void (^)(id))h
{
	if (nhandlers < 16) {
		handlers[nhandlers++] = _Block_copy(h);
	} else {
		say("SweetMetal: more than 16 completed handlers: dropped");
	}
}
- (void)addScheduledHandler:(void (^)(id))h
{
	h(self);                /* nothing to wait for: -commit submits at once */
}
- (void)waitUntilCompleted
{
	if (status) {
		dispatch_group_wait(done, ~0ull);
	}
}
- (void)dealloc
{
	unkeep(self);
	free(kept);
	for (unsigned i = 0; i < nhandlers; i++) {
		_Block_release(handlers[i]);
	}
	os_unfair_lock_lock(&pool_lock);
	int room = cb.stream.handle && upload.handle && npool < sizeof(pool) / sizeof(pool[0]) && status != 5;
	if (room) {
		pool[npool].stream = cb.stream;
		pool[npool++].upload = upload;
	}
	os_unfair_lock_unlock(&pool_lock);
	if (!room) {
		sg_buffer_free(&dev, &cb.stream);
		sg_buffer_free(&dev, &upload);
	}
	if (done) {
		dispatch_release(done);
	}
	[super dealloc];
}
- (void)waitUntilScheduled
{
}
- (double)GPUStartTime { return (double)t1 / 1e9; }
- (double)GPUEndTime { return (double)t2 / 1e9; }
- (double)kernelStartTime { return (double)t1 / 1e9; }
- (double)kernelEndTime { return (double)t2 / 1e9; }
- (uint64_t)status
{
	return status;
}
- (id)error
{
	return (id)0;
}
@end

@implementation SweetMetalComputeEncoder
- (void)dealloc
{
	[owner release];
	[super dealloc];
}
- (void)setComputePipelineState:(id)p
{
	pipe = p;
	keep(owner, p);
}
- (void)setBuffer:(id)buf offset:(uint64_t)off atIndex:(uint64_t)i
{
	if (i >= 16) {
		owner->ok = lenient;
		return;
	}
	SweetMetalBuffer *b = buf;
	uint64_t a = b ? b->b.gpu + off : 0;
	consts[i * 4] = (uint32_t)a;
	consts[i * 4 + 1] = (uint32_t)(a >> 32);
	consts[i * 4 + 2] = consts[i * 4 + 3] = 0;
	nvec4 = i + 1 > nvec4 ? (uint32_t)i + 1 : nvec4;
	if (b) {
		keep(owner, b);
		sg_use(&owner->cb, &b->b, SG_READ | SG_WRITE);
	}
}
- (void)setBytes:(const void *)p length:(uint64_t)n atIndex:(uint64_t)i
{
	if (i >= 16 || n > 16) {
		owner->ok = lenient;
		say("SweetMetal: setBytes: more than 16 bytes or index 16 and up: refused");
		return;
	}
	const unsigned char *s = p;
	unsigned char *d = (unsigned char *)&consts[i * 4];
	for (uint64_t j = 0; j < 16; j++) {
		d[j] = j < n ? s[j] : 0;
	}
	nvec4 = i + 1 > nvec4 ? (uint32_t)i + 1 : nvec4;
}
- (void)dispatchThreadgroups:(MTLSize)g threadsPerThreadgroup:(MTLSize)l
{
	if (pipe == 0) {
		owner->ok = lenient;
		say("SweetMetal: dispatch without a pipeline: refused");
		return;
	}
	const uint32_t gg[3] = { (uint32_t)g.width, (uint32_t)g.height, (uint32_t)g.depth };
	const uint32_t ll[3] = { (uint32_t)l.width, (uint32_t)l.height, (uint32_t)l.depth };
	sg_dispatch(&owner->cb, &pipe->k, consts, nvec4, gg, ll);
}
- (void)endEncoding
{
}
- (uint64_t)dispatchType
{
	return 0;
}
@end

/*
 * The sampler rounds a row up to 64 bytes (boot 406: rows of 32 and 96 bytes
 * came out slanted), and images decoded by the CPU have rows of any multiple
 * of 32: those are sampled from a copy, made again when the surface's seed
 * says that it was written.
 */
static void
refresh(SweetMetalTexture *t)
{
	os_unfair_lock_lock(&copy_lock);
	uint32_t seed = IOSurfaceGetSeed(t->surface);
	/* with a drawing on its way back to the surface, what the surface has is the older picture */
	if ((t->loaded && (t->seed == seed || t->written || t->pending)) || (!t->b.cpu && sg_buffer_map(&dev, &t->b)) ||
	    IOSurfaceLock(t->surface, 1, 0)) {
		os_unfair_lock_unlock(&copy_lock);
		return;
	}
	const char *in = IOSurfaceGetBaseAddress(t->surface);
	for (uint32_t y = 0; in && y < t->height; y++) {
		volatile uint64_t *dst = (volatile uint64_t *)((char *)t->b.cpu + (uint64_t)y * t->pitch);
		const uint64_t *src = (const uint64_t *)(in + (uint64_t)y * t->from);
		for (uint32_t i = 0; i < t->from / 8; i++) {    /* the row is a multiple of 32 bytes and the pitch larger */
			dst[i] = src[i];
		}
	}
	IOSurfaceUnlock(t->surface, 1, 0);
	copy_note(t, "read", seed);
	t->seed = seed;
	t->loaded = 1;
	t->dirty = 1;
	os_unfair_lock_unlock(&copy_lock);
}

/* its pixels need the cache cleaned at commit only if the CPU has written them (an IOSurface: the kernel knows) */
static uint32_t
how_of(SweetMetalTexture *t)
{
	SweetMetalTexture *o = t->parent ? t->parent : t;
	if (o->from) {
		refresh(o);
	}
	uint32_t how = o->dirty ? 0 : SG_UNCHANGED;
	o->dirty = 0;
	return how;
}

static void
wrote(SweetMetalTexture *t)
{
	(t->parent ? t->parent : t)->written = 1;
}

static struct sg_target
target_of(SweetMetalTexture *t)
{
	wrote(t);
	struct sg_target g = { &t->b, t->base, t->width, t->height, t->pitch, 0, 1 /* y up */, how_of(t) };
	sg_target_format(t->format, &g);
	return g;
}

/* a texture's depth and stencil planes, both kept by a test that always passes and writes nothing */
static struct sg_zs
zs_of(SweetMetalTexture *t, uint32_t off)
{
	struct sg_zs z = { &t->b, t->base + off, t->base + off + t->soff, t->format == 250 ? 1 : 4, t->pitch, t->spitch, t->rows,
		0, 0, 0, 0, 0, how_of(t) };
	return z;
}

/* MTLBlitCommandEncoder over sg_copy. Textures have one level; a 3D one's planes come through the origin's z. */
@implementation SweetMetalBlitEncoder
- (void)dealloc
{
	[owner release];
	[super dealloc];
}
- (void)refuse:(const char *)why
{
	char t[120];
	snprintf(t, sizeof(t), "SweetMetal: copy refused: %s", why);
	say(t);
	owner->ok = lenient;
}
/* the copy itself; an impossible one spoils only itself in the window server */
- (void)from:(const struct sg_buffer *)s at:(uint64_t)so row:(uint64_t)sp how:(uint32_t)show
    to:(const struct sg_buffer *)d at:(uint64_t)dof row:(uint64_t)dp how:(uint32_t)dhow width:(uint64_t)w height:(uint64_t)h
{
	int before = owner->cb.err;
	sg_copy(&owner->cb, s, so, sp, show, d, dof, dp, dhow, w, h);
	if (owner->cb.err && !before) {
		if (lenient) {
			owner->cb.err = 0;
		}
		[self refuse:"out of bounds, or too many rows for a command buffer"];
	}
}
static int
in_texture(SweetMetalTexture *t, MTLOrigin o, MTLSize n, uint64_t slice, uint64_t level)
{
	uint64_t z = t->depth && t->type == 7 ? t->depth : 1;
	return slice < (t->depth && t->type != 7 ? t->depth : 1) && !level && o.x <= t->width && n.width <= t->width - o.x && o.y <= t->height && n.height <= t->height - o.y &&
	       o.z <= z && n.depth <= z - o.z;
}
static uint64_t
texture_at(SweetMetalTexture *t, MTLOrigin o, uint64_t z)       /* z: the slice, or the plane from o.z */
{
	return t->base + (o.z + z) * t->layer + o.y * t->pitch + o.x * t->cpp;
}
static int
ours(id t)
{
	return t && object_getClass(t) == (Class)[SweetMetalTexture class];
}
- (void)copyFromTexture:(id)s sourceSlice:(uint64_t)ss sourceLevel:(uint64_t)sl sourceOrigin:(MTLOrigin)so sourceSize:(MTLSize)n
    toTexture:(id)d destinationSlice:(uint64_t)ds destinationLevel:(uint64_t)dl destinationOrigin:(MTLOrigin)dof
{
	SweetMetalTexture *a = s, *b = d;
	if (ours(s) && sl && sl < a->levels) {
		s = a = [a sweetLevel:sl];
		sl = 0;
	}
	if (ours(d) && dl && dl < b->levels) {
		d = b = [b sweetLevel:dl];
		dl = 0;
	}
	if (!ours(s) || !ours(d) || a->cpp != b->cpp || !in_texture(a, so, n, ss, sl) || !in_texture(b, dof, n, ds, dl)) {
		[self refuse:"texture to texture"];
		return;
	}
	keep(owner, s);
	keep(owner, d);
	uint32_t ha = how_of(a), hb = how_of(b);
	wrote(b);
	for (uint64_t z = 0; z < n.depth; z++) {
		[self from:&a->b at:texture_at(a, so, z + ss) row:a->pitch how:ha to:&b->b at:texture_at(b, dof, z + ds) row:b->pitch how:hb
		    width:n.width * a->cpp height:n.height];
	}
}
- (void)copyFromTexture:(id)s sourceSlice:(uint64_t)ss sourceLevel:(uint64_t)sl toTexture:(id)d destinationSlice:(uint64_t)ds
    destinationLevel:(uint64_t)dl sliceCount:(uint64_t)nslices levelCount:(uint64_t)nlevels
{
	if (nslices != 1 || nlevels != 1 || !ours(s)) {
		[self refuse:"slices or levels"];
		return;
	}
	SweetMetalTexture *a = s;
	const MTLOrigin o = { 0, 0, 0 };
	const MTLSize n = { a->width, a->height, a->depth && a->type == 7 ? a->depth : 1 };
	[self copyFromTexture:s sourceSlice:ss sourceLevel:sl sourceOrigin:o sourceSize:n toTexture:d destinationSlice:ds
	    destinationLevel:dl destinationOrigin:o];
}
- (void)copyFromTexture:(id)s toTexture:(id)d
{
	[self copyFromTexture:s sourceSlice:0 sourceLevel:0 toTexture:d destinationSlice:0 destinationLevel:0 sliceCount:1 levelCount:1];
}
- (void)copyFromBuffer:(id)s sourceOffset:(uint64_t)so sourceBytesPerRow:(uint64_t)bpr sourceBytesPerImage:(uint64_t)bpi
    sourceSize:(MTLSize)n toTexture:(id)d destinationSlice:(uint64_t)ds destinationLevel:(uint64_t)dl destinationOrigin:(MTLOrigin)o
{
	SweetMetalBuffer *a = s;
	SweetMetalTexture *b = d;
	if (ours(d) && dl && dl < b->levels) {
		d = b = [b sweetLevel:dl];
		dl = 0;
	}
	if (!s || !ours(d) || !in_texture(b, o, n, ds, dl)) {
		[self refuse:"buffer to texture"];
		return;
	}
	keep(owner, s);
	keep(owner, d);
	uint32_t hb = how_of(b);
	wrote(b);
	for (uint64_t z = 0; z < n.depth; z++) {
		[self from:&a->b at:so + z * bpi row:bpr how:0 to:&b->b at:texture_at(b, o, z + ds) row:b->pitch how:hb
		    width:n.width * b->cpp height:n.height];
	}
}
- (void)copyFromBuffer:(id)s sourceOffset:(uint64_t)so sourceBytesPerRow:(uint64_t)bpr sourceBytesPerImage:(uint64_t)bpi
    sourceSize:(MTLSize)n toTexture:(id)d destinationSlice:(uint64_t)ds destinationLevel:(uint64_t)dl destinationOrigin:(MTLOrigin)o
    options:(uint64_t)opt
{
	(void)opt;              /* depth or stencil alone, PVRTC rows: no such formats here */
	[self copyFromBuffer:s sourceOffset:so sourceBytesPerRow:bpr sourceBytesPerImage:bpi sourceSize:n toTexture:d destinationSlice:ds
	    destinationLevel:dl destinationOrigin:o];
}
- (void)copyFromTexture:(id)s sourceSlice:(uint64_t)ss sourceLevel:(uint64_t)sl sourceOrigin:(MTLOrigin)o sourceSize:(MTLSize)n
    toBuffer:(id)d destinationOffset:(uint64_t)dof destinationBytesPerRow:(uint64_t)bpr destinationBytesPerImage:(uint64_t)bpi
{
	SweetMetalTexture *a = s;
	SweetMetalBuffer *b = d;
	if (ours(s) && sl && sl < a->levels) {
		s = a = [a sweetLevel:sl];
		sl = 0;
	}
	if (!d || !ours(s) || !in_texture(a, o, n, ss, sl)) {
		[self refuse:"texture to buffer"];
		return;
	}
	keep(owner, s);
	keep(owner, d);
	uint32_t ha = how_of(a);
	for (uint64_t z = 0; z < n.depth; z++) {
		[self from:&a->b at:texture_at(a, o, z + ss) row:a->pitch how:ha to:&b->b at:dof + z * bpi row:bpr how:0
		    width:n.width * a->cpp height:n.height];
	}
}
- (void)copyFromTexture:(id)s sourceSlice:(uint64_t)ss sourceLevel:(uint64_t)sl sourceOrigin:(MTLOrigin)o sourceSize:(MTLSize)n
    toBuffer:(id)d destinationOffset:(uint64_t)dof destinationBytesPerRow:(uint64_t)bpr destinationBytesPerImage:(uint64_t)bpi
    options:(uint64_t)opt
{
	(void)opt;
	[self copyFromTexture:s sourceSlice:ss sourceLevel:sl sourceOrigin:o sourceSize:n toBuffer:d destinationOffset:dof
	    destinationBytesPerRow:bpr destinationBytesPerImage:bpi];
}
- (void)copyFromBuffer:(id)s sourceOffset:(uint64_t)so toBuffer:(id)d destinationOffset:(uint64_t)dof size:(uint64_t)n
{
	SweetMetalBuffer *a = s, *b = d;
	if (!s || !d) {
		[self refuse:"buffer to buffer"];
		return;
	}
	keep(owner, s);
	keep(owner, d);
	[self from:&a->b at:so row:n how:0 to:&b->b at:dof row:n how:0 width:n height:1];
}
/* the first bytes from the command buffer's upload memory, then what is there again and again, twice as much each time */
- (void)fillBuffer:(id)d range:(NSRange)r value:(uint8_t)v
{
	SweetMetalBuffer *b = d;
	uint64_t at = (owner->used + 63) & ~63ull, n = r.length < 4096 ? r.length : 4096;
	if (!d || r.location > b->length || r.length > b->length - r.location || at + n > owner->upload.size) {
		[self refuse:"fill"];
		return;
	}
	if (r.length == 0) {
		return;
	}
	keep(owner, d);
	for (uint64_t i = 0; i < n; i++) {
		((volatile uint8_t *)owner->upload.cpu)[at + i] = v;
	}
	owner->used = at + n;
	[self from:&owner->upload at:at row:n how:0 to:&b->b at:r.location row:n how:0 width:n height:1];
	while (n < r.length) {
		uint64_t m = r.length - n < n ? r.length - n : n;
		[self from:&b->b at:r.location row:m how:0 to:&b->b at:r.location + n row:m how:0 width:m height:1];
		n += m;
	}
}
/*
 * Every level drawn from the one above it, bilinear: with halved sizes a
 * pixel's centre lies between four texels, so it is their average. 2D
 * textures of the formats that can be drawn into; any other is sampled from
 * its first level alone from here on.
 */
- (void)generateMipmapsForTexture:(id)t
{
	SweetMetalTexture *x = (SweetMetalTexture *)t;
	struct sg_target f = { 0 };
	if (ours(t) && x->levels > 1 && x->type == 2 && x->depth == 0 && sg_target_format(x->format, &f)) {
		const uint32_t fmt = f.fmt == 2 ? 3 : f.fmt;            /* A8 as R8: its one byte is the first component on both sides */
		for (uint32_t l = 1; l < x->levels; l++) {
			struct sg_target g = target_of(x);
			struct sg_tex s = { &x->b, x->base + level_at(x->pitch, x->height, l - 1), x->width >> (l - 1) ? x->width >> (l - 1) : 1,
				x->height >> (l - 1) ? x->height >> (l - 1) : 1, ((x->pitch >> (l - 1)) + 63) & ~63u, f.bgra, 1, fmt, f.srgb };
			g.offset = x->base + level_at(x->pitch, x->height, l);
			g.width = x->width >> l ? x->width >> l : 1;
			g.height = x->height >> l ? x->height >> l : 1;
			g.pitch = ((x->pitch >> l) + 63) & ~63u;
			g.fmt = fmt;
			owner->cb.blend = 0;
			sg_texture(&owner->cb, &s);
			sg_draw(&owner->cb, &g, &kvs2, &kfstex, 0, 0, &fullscreen, 1024, 32, 0, 4, SG_TRISTRIP | SG_TEXTURE);
			sg_rendered(&owner->cb);
		}
		return;
	}
	if (ours(t) && x->levels > 1) {
		say("SweetMetal: generateMipmaps: not served, the first level is used for all");
		x->levels = 1;
	}
}
- (void)synchronizeResource:(id)r { (void)r; }          /* shared memory */
- (void)synchronizeTexture:(id)t slice:(uint64_t)s level:(uint64_t)l { (void)t; (void)s; (void)l; }
- (void)optimizeContentsForGPUAccess:(id)t { (void)t; }
- (void)optimizeContentsForCPUAccess:(id)t { (void)t; }
- (void)updateFence:(id)f { (void)f; }                  /* a copy is complete before the next command starts */
- (void)waitForFence:(id)f { (void)f; }
- (void)updateFence:(id)f afterStages:(uint64_t)s { (void)f; (void)s; }
- (void)waitForFence:(id)f beforeStages:(uint64_t)s { (void)f; (void)s; }
- (void)insertDebugSignpost:(id)s { (void)s; }
- (void)pushDebugGroup:(id)s { (void)s; }
- (void)popDebugGroup { }
- (void)endEncoding { }
@end

@implementation SweetMetalRenderEncoder
+ (id)encoderFor:(SweetMetalCommandBuffer *)cb pass:(id)desc
{
	id atts = MSG(id)(desc, sel_registerName("colorAttachments"));
	id a0 = MSG(id, uint64_t)(atts, sel_registerName("objectAtIndexedSubscript:"), 0);
	SweetMetalTexture *tex = a0 ? MSG(id)(a0, sel_registerName("texture")) : 0, *into = 0;
	id za = MSG(id)(desc, sel_registerName("depthAttachment")), sa = MSG(id)(desc, sel_registerName("stencilAttachment"));
	SweetMetalTexture *zt = za ? MSG(id)(za, sel_registerName("texture")) : 0, *st = sa ? MSG(id)(sa, sel_registerName("texture")) : 0;
	int nocolor = 0;
	uint64_t slice = 0, zslice = 0, load = tex ? MSG(uint64_t)(a0, sel_registerName("loadAction")) : 0;
	if (zt && (!ours(zt) || !zt->rows)) {
		say("SweetMetal: a depth texture that is not ours: the pass goes without");
		zt = 0;
	}
	if (st && st != zt) {
		if (!zt && ours(st) && st->rows && st->spitch) {
			zt = st;
			za = 0;
		} else {
			say("SweetMetal: a stencil texture apart from the depth one: the pass goes without");
		}
		st = zt == st ? st : 0;
	}
	if (zt) {
		zslice = MSG(uint64_t)(za ? za : sa, sel_registerName("slice"));
		if (zslice >= (zt->depth ? zt->depth : 1)) {
			zslice = 0;
		}
	}
	if (tex == 0 && zt && zt->cpp == 4) {
		tex = zt;               /* depth alone: a colour target the size of it, never written */
		nocolor = 1;
		load = 0;
	}
	if (tex && ours(tex) && !nocolor) {
		uint64_t level = MSG(uint64_t)(a0, sel_registerName("level"));
		if (level && level < tex->levels) {
			tex = [tex sweetLevel:level];
			level = 0;
		}
		slice = MSG(uint64_t)(a0, sel_registerName(tex->type == 7 ? "depthPlane" : "slice"));
		if (slice >= (tex->depth ? tex->depth : 1) || level) {
			char m[160];
			snprintf(m, sizeof(m), "SweetMetal: render pass into slice %llu level %llu of %ux%u type %u depth %u format %u: refused",
			    (unsigned long long)slice, (unsigned long long)level, tex->width, tex->height,
			    tex->type, tex->depth, tex->format);
			say(m);
			cb->ok = lenient;
			return (id)0;
		}
		uint64_t store = MSG(uint64_t)(a0, sel_registerName("storeAction"));
		SweetMetalTexture *r = store == 2 || store == 3 ? MSG(id)(a0, sel_registerName("resolveTexture")) : 0;
		if (r && ours(r) && r != tex) {
			uint64_t rs = MSG(uint64_t)(a0, sel_registerName("resolveSlice"));
			if (r->width != tex->width || r->height != tex->height || r->cpp != tex->cpp || rs >= (r->depth ? r->depth : 1) ||
			    MSG(uint64_t)(a0, sel_registerName("resolveLevel"))) {
				say("SweetMetal: a resolve texture of another size: not filled");
			} else if (store == 2 && load != 1 && (r->pitch & 63) == 0) {
				tex = r;        /* one sample a pixel: draw where the result goes */
				slice = rs;
			} else if (rs == 0) {
				into = r;
			}
		}
	}
	if (tex == 0 || object_getClass((id)tex) != (Class)[SweetMetalTexture class]) {
		say("SweetMetal: render pass without a texture of ours: refused");
		cb->ok = 0;
		return (id)0;
	}
	struct sg_target probe;
	if ((!nocolor && !sg_target_format(tex->format, &probe)) || (tex->pitch & 63)) {
		char t[100];
		snprintf(t, sizeof(t), "SweetMetal: render pass into format %u: refused", tex->format);
		say(t);
		cb->ok = window ? 0 : lenient;
		return (id)0;
	}
	if (window && tex->width == 1125 && tex->height == 2436 && !cb->frame) {
		cb->frame = ++frames;
		trace_asked(cb->frame);
		cb->shown = tracing(cb->frame) ? tex : 0;
	}
	if (cb->shown || (lenient && tracing(frames + 1))) {
		char t[160];
		snprintf(t, sizeof(t), "SweetMetal: pass in frame %u: %ux%u format %u gpu %#llx pitch %u load %llu", cb->frame, tex->width, tex->height,
		    tex->format, (unsigned long long)tex->b.gpu + tex->base, tex->pitch,
		    (unsigned long long)MSG(uint64_t)(a0, sel_registerName("loadAction")));
		say(t);
	}
	SweetMetalRenderEncoder *e = class_createInstance([SweetMetalRenderEncoder class], 0);
	e->owner = [cb retain];
	e->target = tex;
	keep(cb, tex);
	e->toff = nocolor ? 0 : (uint32_t)slice * tex->layer;
	e->nocolor = nocolor;
	e->resolve = into;
	e->ztex = zt;
	e->zoff = zt ? (uint32_t)zslice * zt->layer : 0;
	keep(cb, into);
	keep(cb, zt);
	[e raster];
	e->ras.w = tex->width;
	e->ras.h = tex->height;
	e->ras.zfar = 1;
	e->ras.sw = tex->width;
	e->ras.sh = tex->height;
	e->ras.mask = 15;
	const int zclear = zt && za && MSG(uint64_t)(za, sel_registerName("loadAction")) == 2;
	const int sclear = zt && st && zt->spitch && MSG(uint64_t)(sa, sel_registerName("loadAction")) == 2;
	if (load == 2 || zclear || sclear) {                                    /* MTLLoadActionClear */
		MTLClearColor c = { 0, 0, 0, 0 };
		if (load == 2) {
			c = MSG(MTLClearColor)(a0, sel_registerName("clearColor"));
		}
		const float f[4] = { (float)c.red, (float)c.green, (float)c.blue, (float)c.alpha };
		uint32_t k[4];
		for (int i = 0; i < 4; i++) {
			union { float f; uint32_t u; } x = { f[i] };
			k[i] = x.u;
		}
		struct sg_target g = target_of(tex);
		struct sg_raster ra = e->ras;
		struct sg_zs z;
		g.offset += e->toff;
		if (zclear || sclear) {
			/* depth and stencil in the same draw: every pixel at the clear depth, through tests that always pass and write */
			ra.znear = ra.zfar = zclear ? (float)MSG(double)(za, sel_registerName("clearDepth")) : 0;
			ra.mask = load == 2 ? 15 : 0;
			ra.su = 0;
			z = zs_of(zt, e->zoff);
			z.depth = zclear ? 1u | 2u | 7u << 2 : 0;
			z.stencil = sclear ? 1u | 7u << 8 | 2u << 11 | 2u << 14 | 2u << 17 : 0;
			z.ref = z.ref_bf = sclear ? (MSG(uint32_t)(sa, sel_registerName("clearStencil")) & 255) | 0xffff00u : 0;
			cb->cb.ras = &ra;
			cb->cb.zs = &z;
		}
		cb->cb.blend = 0;
		sg_draw(&cb->cb, &g, &kvs, &kfs, k, 1, &fullscreen, 0, 16, 0, 4, SG_TRISTRIP);
	}
	return [e autorelease];
}
- (void)dealloc
{
	[owner release];
	[super dealloc];
}
/* cull mode, winding and depth bias to the raster state (the window server's streams stay as they are when it asks for nothing) */
- (void)raster
{
	int biased = ras.bias != 0 || ras.slope != 0;
	ras.su = cull || biased || !window ? (uint32_t)(cull & 3) | (ccw ? 0 : 4) | (biased ? 0x800 : 0) : 0;
}
/* the depth and stencil state of a draw; plane: swc_shader_depth */
- (struct sg_zs)depths:(uint32_t)plane
{
	struct sg_zs z = zs_of(ztex, zoff);
	if (zstate) {
		z.depth = zstate->depth;
		z.stencil = zstate->stencil;
		z.ref = zstate->mask | sref;
		z.ref_bf = zstate->mask_bf | sref_bf;
	}
	z.plane = plane;
	return z;
}
- (void)setStencilReferenceValue:(uint32_t)v { sref = sref_bf = v & 255; }
- (void)setStencilFrontReferenceValue:(uint32_t)f backReferenceValue:(uint32_t)b { sref = f & 255; sref_bf = b & 255; }
- (void)setDepthBias:(float)b slopeScale:(float)s clamp:(float)c
{
	ras.bias = b;
	ras.slope = s;
	ras.clamp = c;
	[self raster];
}
- (void)setDepthClipMode:(uint64_t)m { (void)m; }       /* clamping instead of clipping: not served */
- (void)setTriangleFillMode:(uint64_t)m
{
	if (m) {
		say("SweetMetal: lines for triangles: not served, filled");
	}
}
- (void)setVisibilityResultMode:(uint64_t)m offset:(uint64_t)o { (void)m; (void)o; }
- (void)updateFence:(id)f afterStages:(uint64_t)s { (void)f; (void)s; }         /* passes run one after the other */
- (void)waitForFence:(id)f beforeStages:(uint64_t)s { (void)f; (void)s; }
- (void)insertDebugSignpost:(id)s { (void)s; }
- (void)pushDebugGroup:(id)s { (void)s; }
- (void)popDebugGroup { }
- (void)setViewport:(MTLViewport)v
{
	ras.x = (float)v.x;
	ras.y = (float)v.y;
	ras.w = (float)v.w;
	ras.h = (float)v.h;
	ras.znear = (float)v.znear;
	ras.zfar = (float)v.zfar;
}
- (void)setScissorRect:(MTLScissorRect)r
{
	uint64_t w = target->width, h = target->height;
	uint64_t x1 = r.x + r.w < w ? r.x + r.w : w, y1 = r.y + r.h < h ? r.y + r.h : h;
	ras.sx = (uint32_t)r.x;
	ras.sy = (uint32_t)r.y;
	ras.sw = x1 > r.x ? (uint32_t)(x1 - r.x) : 0;
	ras.sh = y1 > r.y ? (uint32_t)(y1 - r.y) : 0;
}
- (void)setBlendColorRed:(float)r green:(float)g blue:(float)b alpha:(float)a
{
	ras.blend[0] = r;
	ras.blend[1] = g;
	ras.blend[2] = b;
	ras.blend[3] = a;
}
- (void)setDepthStencilState:(id)s
{
	keep(owner, s);
	zstate = s && object_getClass(s) == (Class)[SweetMetalDepthState class] ? (SweetMetalDepthState *)s : 0;
}
- (void)setFrontFacingWinding:(uint64_t)w
{
	ccw = w;
	[self raster];
}
- (void)setCullMode:(uint64_t)m
{
	cull = m;
	[self raster];
}

- (void)setRenderPipelineState:(id)p
{
	vcolor = p && object_getClass(p) == (Class)[SweetMetalPipelineVC class];
	textured = p && object_getClass(p) == (Class)[SweetMetalPipelineTex class];
	Class c = p ? object_getClass(p) : 0;
	comp = c == (Class)[SweetMetalPipelineC class] ? (SweetMetalPipelineC *)p : 0;
	keep(owner, p);
	ras.mask = p && c != (Class)[SweetObject class] && ((SweetMetalRPipe *)p)->masked ? ((SweetMetalRPipe *)p)->mask : 15;
	ras.mask = nocolor ? 0 : ras.mask;
	blend = c == (Class)[SweetMetalRPipe class] || vcolor || textured || comp ? ((SweetMetalRPipe *)p)->blend : 0;
}
/* textures and samplers: remembered; a draw asks for what its shaders read, and refuses one that is not ours */
static void
bind_slot(id *slots, unsigned max, id o, uint64_t i)
{
	if (i < max) {
		slots[i] = o;
	}
}
- (void)setFragmentTexture:(id)t atIndex:(uint64_t)i { keep(owner, t); bind_slot(ftexs, SWC_TEXS, t, i); }
- (void)setVertexTexture:(id)t atIndex:(uint64_t)i { keep(owner, t); bind_slot(vtexs, SWC_TEXS, t, i); }
- (void)setFragmentSamplerState:(id)s atIndex:(uint64_t)i { keep(owner, s); bind_slot(fsamps, SWC_SAMPS, s, i); }
- (void)setVertexSamplerState:(id)s atIndex:(uint64_t)i { keep(owner, s); bind_slot(vsamps, SWC_SAMPS, s, i); }
- (void)setFragmentTextures:(const id *)t withRange:(NSRange)r
{
	for (uint64_t i = 0; i < r.length; i++) {
		keep(owner, t[i]);
		bind_slot(ftexs, SWC_TEXS, t[i], r.location + i);
	}
}
- (void)setVertexTextures:(const id *)t withRange:(NSRange)r
{
	for (uint64_t i = 0; i < r.length; i++) {
		keep(owner, t[i]);
		bind_slot(vtexs, SWC_TEXS, t[i], r.location + i);
	}
}
- (void)setFragmentSamplerStates:(const id *)s withRange:(NSRange)r
{
	for (uint64_t i = 0; i < r.length; i++) {
		keep(owner, s[i]);
		bind_slot(fsamps, SWC_SAMPS, s[i], r.location + i);
	}
}
- (void)setVertexSamplerStates:(const id *)s withRange:(NSRange)r
{
	for (uint64_t i = 0; i < r.length; i++) {
		keep(owner, s[i]);
		bind_slot(vsamps, SWC_SAMPS, s[i], r.location + i);
	}
}
/* one stage's textures and samplers, those its shader reads, for swc_emit_draw */
- (void)textures:(const id *)t samplers:(const id *)s for:(const struct swc_shader *)sh into:(struct swc_bindings *)b
{
	uint32_t texs, samps;
	swc_shader_slots(sh, &texs, &samps);
	for (unsigned i = 0; i < SWC_TEXS; i++) {
		SweetMetalTexture *x = (SweetMetalTexture *)t[i];
		if (!(texs >> i & 1) || !x || object_getClass((id)x) != (Class)[SweetMetalTexture class]) {
			continue;               /* swc_emit_draw says which slot has none */
		}
		struct swc_texture k = { x->b.gpu + x->base, x->width, x->height, x->pitch, x->format, x->depth, x->layer, x->levels };
		b->tex[i] = k;
		sg_use(&owner->cb, &x->b, SG_READ | how_of(x));
	}
	for (unsigned i = 0; i < SWC_SAMPS; i++) {
		if ((samps >> i & 1) && s[i] && object_getClass(s[i]) == (Class)[SweetMetalSampler class]) {
			b->samp[i] = ((SweetMetalSampler *)s[i])->s;
		}
	}
}
- (void)setVertexBuffers:(const id *)b offsets:(const uint64_t *)o withRange:(NSRange)r
{
	for (uint64_t i = 0; i < r.length; i++) {
		[self setVertexBuffer:b[i] offset:o[i] atIndex:r.location + i];
	}
}
- (void)setFragmentBuffers:(const id *)b offsets:(const uint64_t *)o withRange:(NSRange)r
{
	for (uint64_t i = 0; i < r.length; i++) {
		[self setFragmentBuffer:b[i] offset:o[i] atIndex:r.location + i];
	}
}
- (void)setFragmentBufferOffset:(uint64_t)off atIndex:(uint64_t)i
{
	if (i < 31) {
		foff[i] = off;
	}
}
- (void)setVertexBuffer:(id)buf offset:(uint64_t)off atIndex:(uint64_t)i
{
	keep(owner, buf);
	if (i == 0) {
		vb = buf ? &((SweetMetalBuffer *)buf)->b : 0;
		vboff = off;
	}
	if (i < 31) {
		vbuf[i] = buf ? &((SweetMetalBuffer *)buf)->b : 0;
		voff[i] = off;
	}
}
- (void)setVertexBufferOffset:(uint64_t)off atIndex:(uint64_t)i
{
	if (i == 0) {
		vboff = off;
	}
	if (i < 31) {
		voff[i] = off;
	}
}
- (void)setFragmentBuffer:(id)buf offset:(uint64_t)off atIndex:(uint64_t)i
{
	keep(owner, buf);
	if (i < 31) {
		fbuf[i] = buf ? &((SweetMetalBuffer *)buf)->b : 0;
		foff[i] = off;
	}
}
/* bytes into the command buffer's upload buffer; their offset there, or -1 */
- (int64_t)upload:(const void *)p length:(uint64_t)n
{
	SweetMetalCommandBuffer *o = owner;
	if (o->used + n > o->upload.size) {
		o->ok = 0;
		return -1;
	}
	const unsigned char *s = p;
	volatile unsigned char *d = (volatile unsigned char *)o->upload.cpu + o->used;
	for (uint64_t j = 0; j < n; j++) {
		d[j] = s[j];
	}
	int64_t at = (int64_t)o->used;
	o->used = (o->used + n + 63) & ~63ull;
	return at;
}
- (void)setVertexBytes:(const void *)p length:(uint64_t)n atIndex:(uint64_t)i
{
	int64_t at = i < 31 ? [self upload:p length:n] : -1;
	if (at < 0) {
		owner->ok = lenient;
		return;
	}
	if (i == 0) {
		vb = &owner->upload;
		vboff = (uint64_t)at;
	}
	vbuf[i] = &owner->upload;
	voff[i] = (uint64_t)at;
}
- (void)setFragmentBytes:(const void *)p length:(uint64_t)n atIndex:(uint64_t)i
{
	int64_t at = i < 31 ? [self upload:p length:n] : -1;    /* a pipeline may be set after its bytes: kept for both kinds */
	if (at < 0) {
		owner->ok = lenient;
		return;
	}
	fbuf[i] = &owner->upload;
	foff[i] = (uint64_t)at;
	if (i >= 16 || n > 16) {
		return;
	}
	const unsigned char *s = p;
	unsigned char *d = (unsigned char *)&color[i * 4];
	for (uint64_t j = 0; j < 16; j++) {
		d[j] = j < n ? s[j] : 0;
	}
	ncolor = i + 1 > ncolor ? (uint32_t)i + 1 : ncolor;
}
/* a draw with compiled shaders: swc_emit_draw's state over the base state of the vertex-colour draw */
- (void)drawCompiled:(uint32_t)prim count:(uint32_t)count draw:(const struct swc_draw *)dr target:(const struct sg_target *)g
{
	static uint32_t state[4096];
	struct swc_vattr va[16];
	unsigned nva = 0;
	static struct swc_bindings vs_, fs_;
	struct swc_buf *vb_ = vs_.buf, *fb_ = fs_.buf;
	SweetMetalPipelineC *p = comp;
	struct sg_cmdbuf *cb = &owner->cb;
	char err[160];
	memset(&vs_, 0, sizeof(vs_));
	memset(&fs_, 0, sizeof(fs_));
	[self textures:vtexs samplers:vsamps for:p->vs into:&vs_];
	[self textures:ftexs samplers:fsamps for:p->fs into:&fs_];
	int fetch = swc_shader_fetch(p->fs);
	if (fetch >= 0) {
		fs_.tex[fetch] = (struct swc_texture){ target->b.gpu + target->base + toff, target->width, target->height, target->pitch, target->format, 0, 0 };
	}
	sg_use(cb, &border, SG_READ);
	for (int i = 0; i < 31; i++) {
		vb_[i].gpu = vbuf[i] ? vbuf[i]->gpu + voff[i] : 0;
		vb_[i].size = vbuf[i] && vbuf[i]->size > voff[i] ? (uint32_t)(vbuf[i]->size - voff[i]) : 0;
		fb_[i].gpu = fbuf[i] ? fbuf[i]->gpu + foff[i] : 0;
		fb_[i].size = fbuf[i] && fbuf[i]->size > foff[i] ? (uint32_t)(fbuf[i]->size - foff[i]) : 0;
		if (vbuf[i]) {
			sg_use(cb, vbuf[i], SG_READ);
		}
		if (fbuf[i]) {
			sg_use(cb, fbuf[i], SG_READ);
		}
	}
	for (uint32_t a = 0; a < 16; a++) {
		const struct sweet_vattr *d = &p->attr[a];
		if (d->format == 0) {
			continue;
		}
		struct swc_vattr *v = &va[nva];
		if (d->buffer >= 31 || !vbuf[d->buffer] || !swc_vertex_format(d->format, v)) {
			snprintf(err, sizeof(err), "SweetMetal: attribute %u: format %u buffer %u not served or not bound", a, d->format, d->buffer);
			say(err);
			owner->ok = lenient;
			return;
		}
		uint64_t skip = d->offset;
		if (p->step[d->buffer] > 2) {
			say("SweetMetal: per-patch vertex step: refused");
			owner->ok = lenient;
			return;
		}
		v->attr = a;
		v->gpu = vb_[d->buffer].gpu + skip;
		v->size = vb_[d->buffer].size > skip ? (uint32_t)(vb_[d->buffer].size - skip) : 0;
		v->stride = p->step[d->buffer] ? p->stride[d->buffer] : 0;     /* MTLVertexStepFunctionConstant: 0 */
		v->instanced = p->step[d->buffer] == 2;
		v->rate = p->rate[d->buffer];
		nva++;
	}
	struct swc_draw k = *dr;
	k.warm = (uint32_t)(warm && fetch < 0);
	uint32_t n = swc_emit_draw(p->vs, p->fs, p->vcode.gpu, p->fcode.gpu, va, nva, &k, &vs_, &fs_, border.gpu, state, 4096, err, sizeof(err));
	if (n == 0) {
		char t[200];
		snprintf(t, sizeof(t), "SweetMetal: compiled draw refused: %s", err);
		say(t);
		owner->ok = lenient;
		return;
	}
	if (owner->shown || trace_left > 0) {
		char t[400];
		int q = snprintf(t, sizeof(t), "SweetMetal: %s %u%s s %u,%u,%u,%u b %x", p->name[0] ? p->name : "?", count, cb->idx ? "i" : "v",
		    ras.sx, ras.sy, ras.sw, ras.sh, cb->blend);
		const struct sg_buffer *pb = nva ? vbuf[p->attr[va[0].attr].buffer] : 0;
		for (int i = 0; i < 3 && pb && pb->cpu; i += 2) {
			float v0[2];
			memcpy(v0, (const char *)pb->cpu + (va[0].gpu - pb->gpu) + i * va[0].stride, 8);
			q += snprintf(t + q, sizeof(t) - q, " %d,%d", (int)v0[0], (int)v0[1]);
		}
		for (int i = 0; i < SWC_TEXS && q < 340; i++) {
			if (fs_.tex[i].gpu) {
				q += snprintf(t + q, sizeof(t) - q, " t%d %ux%u/%u@%llx", i, fs_.tex[i].width, fs_.tex[i].height, fs_.tex[i].format,
				    (unsigned long long)fs_.tex[i].gpu);
			}
		}
		say(t);
	}
	sg_use(cb, &p->vcode, SG_READ | p->clean);
	sg_use(cb, &p->fcode, SG_READ | p->clean);
	p->clean = SG_UNCHANGED;
	cb->ext = state;
	cb->warm = (int)k.warm;
	warm = 1;
	cb->next = n;
	struct sg_zs z;
	if (ztex) {
		z = [self depths:swc_shader_depth(p->fs)];
		cb->zs = &z;
	}
	sg_draw(cb, g, &kvs2, &kfsvc, 0, 0, &fullscreen, 0, 32, 0, count, prim | SG_VCOLOR);
}
- (void)drawPrimitives:(uint64_t)type vertexStart:(uint64_t)first vertexCount:(uint64_t)count
{
	uint32_t prim = type == 3 ? SG_TRIANGLES : type == 4 ? SG_TRISTRIP : 0;     /* MTLPrimitiveTypeTriangle(Strip) */
	if (comp) {
		[self drawPrimitives:type vertexStart:first vertexCount:count instanceCount:1 baseInstance:0];
		return;
	}
	if (prim == 0 || vb == 0) {
		owner->ok = lenient;
		say("SweetMetal: draw of points/lines or without a vertex buffer: refused");
		return;
	}
	if (ras.sw == 0 || ras.sh == 0 || (ras.mask == 0 && !ztex)) {
		return;
	}
	struct sg_target g = target_of(target);
	struct sg_zs z;
	g.offset += toff;
	if (ztex) {
		z = [self depths:0];
		owner->cb.zs = &z;
	}
	owner->cb.ras = &ras;
	owner->cb.blend = blend;
	if (textured) {
		SweetMetalTexture *x = (SweetMetalTexture *)ftexs[0];
		if (x == 0 || object_getClass((id)x) != (Class)[SweetMetalTexture class]) {
			owner->ok = lenient;
			say("SweetMetal: textured draw without a texture of ours: refused");
			return;
		}
		struct sg_tex st = { &x->b, x->base, x->width, x->height, x->pitch, x->format == 80 || x->format == 81, 0 };
		sg_texture(&owner->cb, &st);
		sg_draw(&owner->cb, &g, &kvs2, &kfstex, 0, 0, vb, vboff, 32, (uint32_t)first, (uint32_t)count, prim | SG_TEXTURE);
	} else if (vcolor) {
		sg_draw(&owner->cb, &g, &kvs2, &kfsvc, 0, 0, vb, vboff, 32, (uint32_t)first, (uint32_t)count, prim | SG_VCOLOR);
	} else {
		sg_draw(&owner->cb, &g, &kvs, &kfs, color, ncolor ? ncolor : 1, vb, vboff, 16, (uint32_t)first, (uint32_t)count, prim);
	}
}
- (void)drawPrimitives:(uint64_t)type vertexStart:(uint64_t)first vertexCount:(uint64_t)count instanceCount:(uint64_t)n
{
	[self drawPrimitives:type vertexStart:first vertexCount:count instanceCount:n baseInstance:0];
}
- (void)drawPrimitives:(uint64_t)type vertexStart:(uint64_t)first vertexCount:(uint64_t)count instanceCount:(uint64_t)n
    baseInstance:(uint64_t)bi
{
	if (!comp && n == 1 && bi == 0) {
		[self drawPrimitives:type vertexStart:first vertexCount:count];
		return;
	}
	const struct swc_draw dr = { (int32_t)first, (uint32_t)bi, 0 };
	[self draw:type count:count instances:n indices:0 length:0 at:0 wide:0 bases:&dr];
}
- (void)drawIndexedPrimitives:(uint64_t)type indexCount:(uint64_t)count indexType:(uint64_t)it indexBuffer:(id)b
    indexBufferOffset:(uint64_t)o
{
	[self drawIndexedPrimitives:type indexCount:count indexType:it indexBuffer:b indexBufferOffset:o instanceCount:1 baseVertex:0
	    baseInstance:0];
}
- (void)drawIndexedPrimitives:(uint64_t)type indexCount:(uint64_t)count indexType:(uint64_t)it indexBuffer:(id)b
    indexBufferOffset:(uint64_t)o instanceCount:(uint64_t)n
{
	[self drawIndexedPrimitives:type indexCount:count indexType:it indexBuffer:b indexBufferOffset:o instanceCount:n baseVertex:0
	    baseInstance:0];
}
- (void)drawIndexedPrimitives:(uint64_t)type indexCount:(uint64_t)count indexType:(uint64_t)it indexBuffer:(id)b
    indexBufferOffset:(uint64_t)o instanceCount:(uint64_t)n baseVertex:(int64_t)bv baseInstance:(uint64_t)bi
{
	const struct swc_draw dr = { (int32_t)bv, (uint32_t)bi, 1 };
	if (b == 0 || object_getClass(b) != (Class)[SweetMetalBuffer class] || it > 1) {
		owner->ok = lenient;
		say("SweetMetal: indexed draw without an index buffer of ours: refused");
		return;
	}
	keep(owner, b);
	[self draw:type count:count instances:n indices:&((SweetMetalBuffer *)b)->b
	    length:((SweetMetalBuffer *)b)->length at:o wide:it == 1 bases:&dr];
}
/* every draw with compiled shaders; ib: MTLIndexTypeUInt16 indices, or UInt32 (wide), from byte o of len (ib's own size is whole pages) */
- (void)draw:(uint64_t)type count:(uint64_t)count instances:(uint64_t)n indices:(const struct sg_buffer *)ib
    length:(uint64_t)len at:(uint64_t)o wide:(int)wide bases:(const struct swc_draw *)dr
{
	uint32_t prim = type == 3 ? SG_TRIANGLES : type == 4 ? SG_TRISTRIP : type == 1 ? SG_LINES : type == 2 ? SG_LINESTRIP : 0, size = wide ? 4 : 2;
	if (count == 0 || n == 0 || ras.sw == 0 || ras.sh == 0 || (ras.mask == 0 && !ztex)) {
		return;                 /* nothing to draw */
	}
	if (prim == 0 || !comp || count > 0xffffffffu || n > 0xffffffffu || (o & (size - 1)) ||
	    (ib && (o > len || count > (len - o) / size))) {
		owner->ok = lenient;
		char m[200];
		snprintf(m, sizeof(m), "SweetMetal: draw refused: type %llu, %llu %s x %llu, index offset %llu of %llu, %s pipeline",
		    (unsigned long long)type, (unsigned long long)count, ib ? (wide ? "indices32" : "indices16") : "vertices",
		    (unsigned long long)n, (unsigned long long)o, (unsigned long long)len, comp ? "compiled" : "built-in");
		say(m);
		return;
	}
	struct sg_target g = target_of(target);
	struct sg_cmdbuf *cb = &owner->cb;
	g.offset += toff;
	cb->blend = blend;
	cb->instances = (uint32_t)n;
	cb->idx = 0;
	if (ib) {
		sg_use(cb, ib, SG_READ);
		cb->idx = ib->gpu + o;
		cb->idxmax = (uint32_t)((len - o) / size);
		cb->idx32 = (uint32_t)wide;
	}
	cb->ras = &ras;
	os_unfair_lock_lock(&enc_lock);         /* its scratch is static */
	[self drawCompiled:prim count:(uint32_t)count draw:dr target:&g];
	os_unfair_lock_unlock(&enc_lock);
}
- (void)endEncoding
{
	if (resolve) {
		[[owner blitCommandEncoder] copyFromTexture:(id)target toTexture:(id)resolve];
		resolve = 0;
	}
}
@end

/*
 * Vision runs its networks with Metal Performance Shaders on the default Metal
 * device, and MPS aborts on a GPU that is not Apple's ("Failed to get
 * MPSDevice": the photo wallpaper). Vision takes the CPU when it has no Metal
 * device, so its own question for one is answered with none.
 */
static id
no_device(id self, SEL s)
{
	(void)self;
	(void)s;
	return (id)0;
}
static void
vision_on_cpu(void)
{
	static BOOL done;
	Class c = done ? (Class)0 : (Class)objc_getClass("VNProcessingDevice");
	if (c) {
		done = 1;
		class_replaceMethod(object_getClass((id)c), sel_registerName("defaultMetalDevice"), (IMP)no_device, "@16@0:8");
		say("SweetMetal: Vision: its networks run on the CPU");
	}
}

/*
 * CoreImage takes OpenGL when the Metal device is not of an Apple family it
 * knows (0x1949a2f1c), and calls null functions: there is no OpenGL ES here
 * (Safari and Photos, a long press on a picture). Without that context
 * +contextWithOptions: gives nil instead.
 */
static id
no_gl_context(id self, SEL s, id options)
{
	(void)self;
	(void)s;
	(void)options;
	say("SweetMetal: CoreImage asked for an OpenGL context: none");
	return (id)0;
}
static void
coreimage_without_gl(void)
{
	static BOOL done;
	Class c = done ? (Class)0 : (Class)objc_getClass("CIContext");
	if (c) {
		done = 1;
		class_replaceMethod(object_getClass((id)c), sel_registerName("internalGLContextWithOptions:"), (IMP)no_gl_context, "@24@0:8@16");
	}
}

/* --- the device --- */
@implementation SweetMetalDevice

- (id)initWithAcceleratorPort:(unsigned int)port
{
	char t[120];
	snprintf(t, sizeof(t), "SweetMetal: -initWithAcceleratorPort: %u", port);
	say(t);
	/* the test program, the window server while it goes well, and the apps in APPS_FILE */
	coreimage_without_gl();
	const BOOL test = strcmp(getprogname(), "sweet-gputest") == 0;
	window = strcmp(getprogname(), "backboardd") == 0;
	if (!test && !(dev.conn && (window ? ws_allowed() : app_allowed()))) {
		return (id)0;
	}
	lenient = !test;
	if (!window && !test) {
		vision_on_cpu();
		swc_cache_dir("/private/var/sweet-shaders-apps");       /* apps can write there: never read by the window server */
	}
	self = [super init];
	accel = port;
	device = self;
	static const uint32_t tri[16] = {
		0xbf800000, 0xbf800000, 0, 0x3f800000, 0x3f800000, 0xbf800000, 0, 0x3f800000,
		0xbf800000, 0x3f800000, 0, 0x3f800000, 0x3f800000, 0x3f800000, 0, 0x3f800000,
	};
	if (sg_kernel_new(&dev, &kvs, vs_pass, 1, 1) || sg_kernel_new(&dev, &kfs, fs_const, 1, 1) ||
	    sg_kernel_new(&dev, &kvs2, vs_pass, 1, 2) || sg_kernel_new(&dev, &kfsvc, fs_vcolor, FS_VCOLOR_UNITS, 2) ||
	    sg_kernel_new(&dev, &kfstex, fs_tex, FS_TEX_UNITS, 3) || sg_buffer_new(&dev, &border, 4096) ||
	    sg_buffer_new(&dev, &fullscreen, 4096)) {
		say("SweetMetal: no memory for the fixed pipeline");
	} else {
		for (int i = 0; i < 16; i++) {
			fullscreen.cpu[i] = tri[i];
		}
		/* at 1024 the same strip with texture coordinates, the first row at the top (generateMipmaps) */
		for (int i = 0; i < 4; i++) {
			volatile uint32_t *q = fullscreen.cpu + 256 + i * 8;
			for (int j = 0; j < 4; j++) {
				q[j] = tri[i * 4 + j];
			}
			q[4] = i & 1 ? 0x3f800000 : 0;
			q[5] = i & 2 ? 0 : 0x3f800000;
			q[6] = q[7] = 0;
		}
	}
	snprintf(t, sizeof(t), "SweetMetal: a device for accelerator port %u (%s), chip %#llx", port,
	    self ? "made" : "_MTLDevice init gave nil", (unsigned long long)dev.chip);
	say(t);
	return self;
}

- (id)name
{
	if (name == 0) {
		name = CFStringCreateWithCString(0, "Adreno 512 (SweetMetal)", 0x08000100 /* kCFStringEncodingUTF8 */);
	}
	return (id)name;
}

- (uint64_t)registryID { return accel; }
- (uint64_t)maxBufferLength { return 128ull << 20; }    /* HG_MAX_BO_SIZE */
- (MTLSize)maxThreadsPerThreadgroup { MTLSize s = { 1024, 1024, 1024 }; return s; }
- (BOOL)hasUnifiedMemory { return 1; }
/* what CoreAnimation's Metal context asks when it is made (QuartzCore 20H392, 0x188487e28) */
- (uint64_t)maxFragmentTextures { return SWC_TEXS; }
- (uint64_t)maxFragmentSamplers { return SWC_SAMPS; }
- (uint64_t)maxVertexTextures { return SWC_TEXS; }
- (uint64_t)maxVertexSamplers { return SWC_SAMPS; }
- (uint64_t)maxTextureWidth2D { return 8192; }
- (uint64_t)maxTextureHeight2D { return 8192; }
- (uint64_t)maxColorAttachments { return 1; }            /* one served; the context then keeps to one */
- (uint64_t)minConstantBufferAlignmentBytes { return 64; }
- (uint64_t)minBufferNoCopyAlignmentBytes { return 16384; }
- (uint64_t)linearTextureAlignmentBytes { return 64; }
- (uint64_t)deviceLinearTextureAlignmentBytes { return 64; }
- (uint64_t)deviceLinearReadOnlyTextureAlignmentBytes { return 64; }
- (uint64_t)iosurfaceTextureAlignmentBytes { return 64; }
- (uint64_t)iosurfaceReadOnlyTextureAlignmentBytes { return 32; }        /* other rows: refresh() */
/* the half registers; QuartzCore has its fragment shaders in half precision only (fixed_frag_lph_*) */
- (BOOL)supportsNativeHardwareFP16 { return 1; }
- (BOOL)supportsFamily:(int64_t)f { (void)f; coreimage_without_gl(); vision_on_cpu(); return 0; }  /* loaded after the device was made */
- (BOOL)supportsFeatureSet:(uint64_t)f { (void)f; return 0; }
- (id)vendorName
{
	static CFStringRef v;
	if (!v) {
		v = CFStringCreateWithCString(0, "Qualcomm", 0x08000100);
	}
	return (id)v;
}
/* Apple's precompiled pipelines (default.pipelinelib) are for its own GPUs: none, everything compiles from AIR */
- (id)newPipelineLibraryWithFilePath:(id)path error:(id *)err
{
	(void)path;
	if (err) {
		*err = (id)0;
	}
	return (id)0;
}
/* one face's part of RB_STENCIL_CONTROL (at bit 8) and RB_STENCILREFMASK; no descriptor: always passes, keeps */
static uint32_t
stencil_face(id s, uint32_t *mask)
{
	*mask = 0xffff00u;
	if (!s) {
		return 7u << 8;
	}
	*mask = (MSG(uint32_t)(s, sel_registerName("readMask")) & 255) << 8 | (MSG(uint32_t)(s, sel_registerName("writeMask")) & 255) << 16;
	return ((uint32_t)MSG(uint64_t)(s, sel_registerName("stencilCompareFunction")) & 7) << 8 |
	    ((uint32_t)MSG(uint64_t)(s, sel_registerName("stencilFailureOperation")) & 7) << 11 |
	    ((uint32_t)MSG(uint64_t)(s, sel_registerName("depthStencilPassOperation")) & 7) << 14 |
	    ((uint32_t)MSG(uint64_t)(s, sel_registerName("depthFailureOperation")) & 7) << 17;
}
- (id)newDepthStencilStateWithDescriptor:(id)d
{
	SweetMetalDepthState *s = make([SweetMetalDepthState class]);
	if (d) {
		uint32_t f = (uint32_t)MSG(uint64_t)(d, sel_registerName("depthCompareFunction")) & 7;
		uint32_t w = MSG(BOOL)(d, sel_registerName("isDepthWriteEnabled")) ? 2 : 0;
		s->depth = f != 7 || w ? 1u | w | f << 2 | 0x40u : 0;   /* test, write, function, read */
		id a = MSG(id)(d, sel_registerName("frontFaceStencil")), b = MSG(id)(d, sel_registerName("backFaceStencil"));
		uint32_t x = stencil_face(a, &s->mask), y = stencil_face(b, &s->mask_bf);
		if (x != 7u << 8 || y != 7u << 8) {
			s->stencil = 7u | x | y << 12;                  /* both faces, read */
		}
	}
	return s;
}
- (id)newFence { return make([SweetObject class]); }            /* everything runs in the order committed */
- (id)newEvent { return make([SweetObject class]); }
- (BOOL)supportsTextureSampleCount:(uint64_t)n { return n == 1 || n == 2 || n == 4; }  /* taken, one sample stored */

- (id)newBufferWithLength:(uint64_t)n options:(uint64_t)o
{
	(void)o;
	SweetMetalBuffer *b = make([SweetMetalBuffer class]);
	if (n == 0 || sg_buffer_new(&dev, &b->b, n) != 0) {
		return (id)0;
	}
	b->length = n;
	return b;
}

- (id)newBufferWithBytes:(const void *)p length:(uint64_t)n options:(uint64_t)o
{
	SweetMetalBuffer *b = [self newBufferWithLength:n options:o];
	if (b) {
		const unsigned char *s = p;
		volatile unsigned char *d = (volatile unsigned char *)b->b.cpu;
		for (uint64_t i = 0; i < n; i++) {
			d[i] = s[i];
		}
	}
	return b;
}

- (id)newTextureWithDescriptor:(id)d
{
	uint64_t w = MSG(uint64_t)(d, sel_registerName("width")), h = MSG(uint64_t)(d, sel_registerName("height"));
	uint64_t f = MSG(uint64_t)(d, sel_registerName("pixelFormat"));
	uint64_t ty = MSG(uint64_t)(d, sel_registerName("textureType"));
	uint64_t dz = 1;
	uint32_t cpp = swc_texture_format((uint32_t)f);
	const int zf = f == 250 || f == 252 || f == 260;
	if (w == 0 || h == 0 || w > 8192 || h > 8192 || cpp == 0 || (ty > 5 && ty != 7) || ty == 1 ||
	    (dz = ty == 7 ? MSG(uint64_t)(d, sel_registerName("depth")) : ty == 3 ? MSG(uint64_t)(d, sel_registerName("arrayLength")) :
	    ty == 5 ? 6 : 1) == 0 || dz > 512) {
		char t[120];
		snprintf(t, sizeof(t), "SweetMetal: texture %llux%llu type %llu format %llu: refused",
		    (unsigned long long)w, (unsigned long long)h, (unsigned long long)ty, (unsigned long long)f);
		say(t);
		return (id)0;
	}
	SweetMetalTexture *t = make([SweetMetalTexture class]);
	t->width = (uint32_t)w;
	t->height = (uint32_t)h;
	t->cpp = cpp;
	t->pitch = ((uint32_t)w * cpp + 63) & ~63u;
	t->format = (uint32_t)f;
	t->type = (uint32_t)ty;
	uint64_t one = (uint64_t)t->pitch * h;
	if (ty == 4) {
		t->samples = (uint32_t)MSG(uint64_t)(d, sel_registerName("sampleCount"));
	}
	if (zf) {               /* the depth plane, then the stencil's; sides rounded up as for the unit's own tiles */
		t->pitch = ((uint32_t)w * cpp + 255) & ~255u;
		t->rows = ((uint32_t)h + 31) & ~31u;
		one = (uint64_t)t->pitch * t->rows;
		if (f == 260) {
			t->soff = (uint32_t)((one + 4095) & ~4095ull);
			t->spitch = ((uint32_t)w + 255) & ~255u;
			one = t->soff + (uint64_t)t->spitch * t->rows;
		}
	}
	uint64_t nl = ty == 2 && !zf ? MSG(uint64_t)(d, sel_registerName("mipmapLevelCount")) : 1;
	while (nl > 1 && !((w | h) >> (nl - 1))) {
		nl--;                   /* more than down to 1x1 */
	}
	if (nl > 1) {           /* and 32 rows more, as Mesa's fd5_layout: the unit reads ahead of the last level */
		t->levels = (uint32_t)nl;
		one = level_at(t->pitch, (uint32_t)h, (uint32_t)nl) + 32ull * t->pitch;
	}
	if (ty == 7 || ty == 3 || ty == 5) {
		t->depth = (uint32_t)dz;
		t->layer = (uint32_t)((one + 4095) & ~4095ull);
		one = t->layer * dz;
	}
	if (sg_buffer_new(&dev, &t->b, one) != 0) {
		char m[120];
		snprintf(m, sizeof(m), "SweetMetal: no memory for a texture %llux%llu x %llu format %llu", (unsigned long long)w,
		    (unsigned long long)h, (unsigned long long)dz, (unsigned long long)f);
		say(m);
		t->b.handle = 0;
		t->shared = 0;
		return (id)0;
	}
	return t;
}

/*
 * An IOSurface as a texture (kernel 0280): its own memory, so that a render
 * pass draws into what CoreAnimation shows. Contiguous surfaces only (the
 * GPU sees physical addresses); one-plane formats; rows a multiple of 32
 * bytes (64 to draw into: RB_MRT_PITCH counts 64-byte units).
 */
- (id)newTextureWithDescriptor:(id)d iosurface:(void *)surface plane:(uint64_t)plane
{
	SweetMetalTexture *x = [self sweetTextureWithDescriptor:d surfaceID:surface ? IOSurfaceGetID(surface) : 0 plane:plane];
	if (!x) {
		return (id)0;
	}
	x->surface = [(id)surface retain];
	copy_note(x, x->pitch & 63 ? "wanted" : "not needed", IOSurfaceGetSeed(surface));
	if (x->pitch & 63) {
		SweetMetalTexture *first = 0;
		os_unfair_lock_lock(&surf_lock);
		for (int i = 0; i < 128 && !first; i++) {
			SweetMetalTexture *c = copies[i];
			if (c && IOSurfaceGetID(c->surface) == IOSurfaceGetID(surface) && c->cpp == x->cpp && c->width == x->width && c->height == x->height &&
			    objc_msgSend_try((id)c, sel_registerName("_tryRetain"))) {     /* NO: it is going away */
				first = c;
			}
		}
		os_unfair_lock_unlock(&surf_lock);
		if (first) {
			id v = [first newTextureViewWithPixelFormat:x->format];
			[first release];
			[x release];
			return v;
		}
		struct sg_buffer n;
		uint32_t p = (x->pitch + 63) & ~63u;
		if (sg_buffer_new(&dev, &n, (uint64_t)p * x->height) != 0) {
			say("SweetMetal: no memory for the copy of a surface: its rows will slant");
			return x;
		}
		os_unfair_lock_lock(&surf_lock);
		if (surf_unref(x->b.handle)) {
			sg_buffer_free(&dev, &x->b);
		}
		os_unfair_lock_unlock(&surf_lock);
		x->b = n;
		x->shared = 0;
		x->base = 0;
		x->from = x->pitch;
		x->pitch = p;
		os_unfair_lock_lock(&surf_lock);
		for (int i = 0; i < 128; i++) {
			if (!copies[i]) {
				copies[i] = x;
				break;
			}
		}
		os_unfair_lock_unlock(&surf_lock);
	}
	return x;
}

/* the same by IOSurface ID, without the IOSurface mapped in this process (mtldev: 6 MB jetsam limit) */
- (id)sweetTextureWithDescriptor:(id)d surfaceID:(uint32_t)sid plane:(uint64_t)plane
{
	char t[120];
	struct sg_surface info;
	SweetMetalTexture *x = make([SweetMetalTexture class]);
	os_unfair_lock_lock(&surf_lock);
	int r = plane == 0 && sid ? sg_surface_gpu(&dev, sid, &x->b, &info) : -1;     /* mapped on first CPU use */
	if (r == 0) {
		surf_ref(x->b.handle);
		x->shared = 1;
	}
	os_unfair_lock_unlock(&surf_lock);
	uint64_t f = MSG(uint64_t)(d, sel_registerName("pixelFormat"));
	uint32_t cpp = swc_texture_format((uint32_t)f);
	if (r || (info.rowBytes & 31) || cpp == 0 || (uint64_t)info.width * cpp > info.rowBytes) {
		snprintf(t, sizeof(t), "SweetMetal: IOSurface %u as a texture: %#x (format %llu, rows %u bytes): refused", sid, r,
		    (unsigned long long)f, r ? 0 : info.rowBytes);
		say(t);
		[x release];
		return (id)0;
	}
	x->width = info.width;
	x->height = info.height;
	x->pitch = info.rowBytes;
	x->format = (uint32_t)f;
	x->base = info.offset;
	x->type = 2;
	x->cpp = cpp;
	return x;
}

/* the descriptor's functions, if they are ours: compiled, with its vertex descriptor; 0 if they are not ours */
static struct swc_shader *
compile_function(SweetMetalFunction *f, id *err)
{
	char e[200], t[360];
	struct swc_constant_decl d[128];
	struct swc_shader *s = 0;
	int nd = f->specialized ? 0 : swc_function_constants(f->lib->bytes, f->lib->size, f->fname, d, 128);
	for (int i = 0; i < nd && i < 128; i++) {
		if (d[i].required) {
			snprintf(e, sizeof(e), "needs constant %s: made without constant values", d[i].name);
			goto bad;
		}
	}
	os_unfair_lock_lock(&comp_lock);
	s = swc_shader_new(f->lib->bytes, f->lib->size, f->fname, f->fc, f->nfc, 512, e, sizeof(e));
	os_unfair_lock_unlock(&comp_lock);
	if (s) {
		return s;
	}
bad:
	snprintf(t, sizeof(t), "SweetMetal: %s: %s", f->fname, e);
	*err = metal_error(t);
	return 0;
}

static SweetMetalPipelineC *
compiled_pipeline(id d, id *cerr)
{
	id vf = MSG(id)(d, sel_registerName("vertexFunction"));
	id ff = MSG(id)(d, sel_registerName("fragmentFunction"));
	Class fc = (Class)[SweetMetalFunction class];
	if (!vf || !ff || object_getClass(vf) != fc || object_getClass(ff) != fc) {
		return 0;
	}
	SweetMetalFunction *v = (SweetMetalFunction *)vf, *f = (SweetMetalFunction *)ff;
	char err[200], t[240];
	struct swc_shader *vs = compile_function(v, cerr);
	if (!vs) {
		return 0;
	}
	struct swc_shader *fs = compile_function(f, cerr);
	if (!fs) {
		swc_shader_free(vs);
		return 0;
	}
	SweetMetalPipelineC *p = make([SweetMetalPipelineC class]);
	p->vs = vs;
	p->fs = fs;
	uint32_t nv, nf;
	const uint32_t *cv = swc_shader_code(vs, &nv), *cf = swc_shader_code(fs, &nf);
	if (sg_buffer_new(&dev, &p->vcode, (nv * 4 + 4095) & ~4095u) || sg_buffer_new(&dev, &p->fcode, (nf * 4 + 4095) & ~4095u)) {
		*cerr = metal_error("SweetMetal: no memory for shader code");
		return 0;
	}
	for (uint32_t i = 0; i < nv; i++) {
		p->vcode.cpu[i] = cv[i];
	}
	for (uint32_t i = 0; i < nf; i++) {
		p->fcode.cpu[i] = cf[i];
	}
	id vd = MSG(id)(d, sel_registerName("vertexDescriptor"));
	if (vd) {
		id as = MSG(id)(vd, sel_registerName("attributes")), ls = MSG(id)(vd, sel_registerName("layouts"));
		SEL at = sel_registerName("objectAtIndexedSubscript:");
		for (uint64_t i = 0; i < 16; i++) {
			id a = MSG(id, uint64_t)(as, at, i);
			if (a) {
				p->attr[i].format = (uint32_t)MSG(uint64_t)(a, sel_registerName("format"));
				p->attr[i].offset = (uint32_t)MSG(uint64_t)(a, sel_registerName("offset"));
				p->attr[i].buffer = (uint32_t)MSG(uint64_t)(a, sel_registerName("bufferIndex"));
			}
		}
		for (uint64_t i = 0; i < 31; i++) {
			id l = MSG(id, uint64_t)(ls, at, i);
			if (l) {
				p->stride[i] = (uint32_t)MSG(uint64_t)(l, sel_registerName("stride"));
				p->step[i] = (uint32_t)MSG(uint64_t)(l, sel_registerName("stepFunction"));
				p->rate[i] = (uint32_t)MSG(uint64_t)(l, sel_registerName("stepRate"));
			}
		}
	}
	swc_shader_info(vs, err, sizeof(err));
	snprintf(t, sizeof(t), "SweetMetal: compiled %s: %s", v->fname, err);
	say(t);
	swc_shader_info(fs, err, sizeof(err));
	snprintf(t, sizeof(t), "SweetMetal: compiled %s: %s", f->fname, err);
	say(t);
	return p;
}

- (id)newRenderPipelineStateWithDescriptor:(id)d error:(id *)err
{
	if (err) {
		*err = (id)0;
	}
	id cerr = 0;
	SweetMetalPipelineC *cp = d ? compiled_pipeline(d, &cerr) : 0;
	if (cerr) {             /* our functions, and they did not compile: no pipeline, not a stand-in */
		if (err) {
			*err = cerr;
		}
		return (id)0;
	}
	/*
	 * Two fixed pipelines until there is a shader compiler: position from
	 * vertex buffer 0 (float4) and the colour from fragment bytes 0; or, for
	 * a descriptor labelled "sweet.vertexcolor", float4 position + float4
	 * colour per vertex (stride 32), the colour interpolated.
	 */
	char l[64] = "";
	id label = d ? MSG(id)(d, sel_registerName("label")) : 0;
	if (label) {
		CFStringGetCString((CFStringRef)label, l, sizeof(l), 0x08000100 /* UTF-8 */);
	}
	SweetMetalRPipe *p = cp ? (SweetMetalRPipe *)cp : make(strcmp(l, "sweet.vertexcolor") == 0 ? [SweetMetalPipelineVC class] :
	    strcmp(l, "sweet.texture") == 0 ? [SweetMetalPipelineTex class] : [SweetMetalRPipe class]);
	/* colour attachment 0 blending: MTLRenderPipelineColorAttachmentDescriptor */
	id ca = d ? MSG(id, uint64_t)(MSG(id)(d, sel_registerName("colorAttachments")), sel_registerName("objectAtIndexedSubscript:"), (uint64_t)0) : 0;
	if (p && ca) {
		uint64_t m = MSG(uint64_t)(ca, sel_registerName("writeMask"));          /* MTLColorWriteMask: red 8, green 4, blue 2, alpha 1 */
		p->mask = (uint32_t)((m >> 3 & 1) | (m >> 1 & 2) | (m << 1 & 4) | (m << 3 & 8));
		p->masked = 1;
	}
	if (p && ca && MSG(BOOL)(ca, sel_registerName("isBlendingEnabled"))) {
		uint64_t f[6] = {
			MSG(uint64_t)(ca, sel_registerName("sourceRGBBlendFactor")), MSG(uint64_t)(ca, sel_registerName("destinationRGBBlendFactor")),
			MSG(uint64_t)(ca, sel_registerName("rgbBlendOperation")), MSG(uint64_t)(ca, sel_registerName("sourceAlphaBlendFactor")),
			MSG(uint64_t)(ca, sel_registerName("destinationAlphaBlendFactor")), MSG(uint64_t)(ca, sel_registerName("alphaBlendOperation")),
		};
		p->blend = sg_blend_control((uint32_t)f[0], (uint32_t)f[1], (uint32_t)f[2], (uint32_t)f[3], (uint32_t)f[4], (uint32_t)f[5]);
		char t[100];
		snprintf(p->name, sizeof(p->name), "%s", strncmp(l, "com.apple.coreanimation.draw.", 29) == 0 ? l + 29 : l);  /* after "com.apple.coreanimation.draw" */
		snprintf(t, sizeof(t), "SweetMetal: pipeline %s: blend %llu %llu %llu / %llu %llu %llu -> %08x", l, (unsigned long long)f[0],
		    (unsigned long long)f[1], (unsigned long long)f[2], (unsigned long long)f[3], (unsigned long long)f[4], (unsigned long long)f[5], p->blend);
		say(t);
	}
	return p;
}

- (id)newRenderPipelineStateWithDescriptor:(id)d options:(uint64_t)o reflection:(id *)r error:(id *)err
{
	(void)o;
	if (r) {
		*r = (id)0;             /* not made */
	}
	return [self newRenderPipelineStateWithDescriptor:d error:err];
}
- (id)newComputePipelineStateWithFunction:(id)f error:(id *)err
{
	(void)f;
	if (err) {
		*err = metal_error("SweetMetal: compiled compute pipelines are not served yet");
	}
	return (id)0;
}
- (id)newDefaultLibraryWithBundle:(id)bundle error:(id *)err
{
	id n = [(id)CFStringCreateWithCString(0, "default", 0x08000100) autorelease], x = [(id)CFStringCreateWithCString(0, "metallib", 0x08000100) autorelease];
	id path = bundle ? MSG(id, id, id)(bundle, sel_registerName("pathForResource:ofType:"), n, x) : (id)0;
	return [self newLibraryWithFile:path error:err];
}
- (id)newSamplerStateWithDescriptor:(id)d
{
	if (!d) {
		return (id)0;
	}
	struct swc_sampler_desc k = {
		.min_filter = (uint32_t)MSG(uint64_t)(d, sel_registerName("minFilter")),
		.mag_filter = (uint32_t)MSG(uint64_t)(d, sel_registerName("magFilter")),
		.mip_filter = (uint32_t)MSG(uint64_t)(d, sel_registerName("mipFilter")),
		.address = { (uint32_t)MSG(uint64_t)(d, sel_registerName("sAddressMode")),
		    (uint32_t)MSG(uint64_t)(d, sel_registerName("tAddressMode")), (uint32_t)MSG(uint64_t)(d, sel_registerName("rAddressMode")) },
		.anisotropy = (uint32_t)MSG(uint64_t)(d, sel_registerName("maxAnisotropy")),
		.pixel_coord = !MSG(BOOL)(d, sel_registerName("normalizedCoordinates")),
		.compare = (uint32_t)MSG(uint64_t)(d, sel_registerName("compareFunction")),
		.border = (uint32_t)MSG(uint64_t)(d, sel_registerName("borderColor")),
		.lod_min = MSG(float)(d, sel_registerName("lodMinClamp")), .lod_max = MSG(float)(d, sel_registerName("lodMaxClamp")),
	};
	SweetMetalSampler *s = make([SweetMetalSampler class]);
	if (!swc_sampler_state(&k, &s->s)) {
		char t[120];
		snprintf(t, sizeof(t), "SweetMetal: sampler filters %u %u %u, address %u %u %u, border %u: refused", k.min_filter,
		    k.mag_filter, k.mip_filter, k.address[0], k.address[1], k.address[2], k.border);
		say(t);
		return (id)0;
	}
	return s;
}

- (id)newCommandQueue
{
	return make([SweetMetalCommandQueue class]);
}

/* libraries: the .metallib's bytes, kept; functions compile when a pipeline uses them */
static id
library_of(const void *p, size_t n)
{
	if (!p || n < 4 || swc_library_functions(p, n) < 0) {
		return (id)0;
	}
	SweetMetalLibrary *l = make([SweetMetalLibrary class]);
	l->bytes = malloc(n);
	if (!l->bytes) {
		return (id)0;
	}
	memcpy(l->bytes, p, n);
	l->size = n;
	return l;
}

static id
library_at(const char *path)
{
	int fd = open(path, 0);
	if (fd < 0) {
		return (id)0;
	}
	long n = lseek(fd, 0, 2);
	void *b = n > 0 ? malloc((size_t)n) : 0;
	id l = 0;
	if (b && lseek(fd, 0, 0) == 0 && read(fd, b, (size_t)n) == n) {
		l = library_of(b, (size_t)n);
	}
	free(b);
	close(fd);
	char t[200];
	snprintf(t, sizeof(t), "SweetMetal: library %s: %s", path, l ? "ours" : "not read");
	say(t);
	return l;
}

- (id)newLibraryWithData:(id)data error:(id *)err
{
	if (err) {
		*err = (id)0;
	}
	const void *p = 0;
	size_t n = 0;
	void *m = data ? dispatch_data_create_map((void *)data, &p, &n) : 0;
	(void)m;
	return library_of(p, n);
}

- (id)newLibraryWithFile:(id)path error:(id *)err
{
	if (err) {
		*err = (id)0;
	}
	char t[512] = "";
	if (!path || !CFStringGetCString((CFStringRef)path, t, sizeof(t), 0x08000100)) {
		return (id)0;
	}
	return library_at(t);
}

- (id)newLibraryWithURL:(id)url error:(id *)err
{
	if (err) {
		*err = (id)0;
	}
	unsigned char t[512];
	if (!url || !CFURLGetFileSystemRepresentation((void *)url, 1, t, sizeof(t))) {
		return (id)0;
	}
	return library_at((const char *)t);
}

- (id)newCommandQueueWithMaxCommandBufferCount:(uint64_t)n
{
	(void)n;
	return [self newCommandQueue];
}

/* private: a compute pipeline from ir3 words (whole 16-instruction units: count is in 32-bit words) */
- (id)sweetComputePipelineWithWords:(const uint32_t *)w count:(uint64_t)n fullRegisters:(uint64_t)regs
{
	SweetMetalPipeline *p = make([SweetMetalPipeline class]);
	if (n == 0 || n % 32 || sg_kernel_new(&dev, &p->k, w, (uint32_t)(n / 32), (uint32_t)regs) != 0) {
		return (id)0;
	}
	return p;
}

+ (BOOL)resolveInstanceMethod:(SEL)asked
{
	return resolve_zero((Class)self, "device", asked);
}

@end

__attribute__((constructor)) static void
sweetmetal_load(void)
{
	static const struct { const char *proto; int on; } list[] = {
		{ "MTLDevice", 0 }, { "MTLDeviceSPI", 0 }, { "MTLBuffer", 1 }, { "MTLResource", 1 },
		{ "MTLCommandQueue", 2 }, { "MTLCommandBuffer", 3 }, { "MTLComputeCommandEncoder", 4 },
		{ "MTLCommandEncoder", 4 }, { "MTLComputePipelineState", 5 }, { "MTLTexture", 6 },
		{ "MTLRenderCommandEncoder", 7 }, { "MTLSamplerState", 8 }, { "MTLLibrary", 9 }, { "MTLFunction", 10 },
		{ "MTLRenderPipelineState", 11 }, { "MTLCommandQueueSPI", 2 }, { "MTLCommandBufferSPI", 3 },
		{ "MTLRenderCommandEncoderSPI", 7 }, { "MTLTextureSPI", 6 }, { "MTLBufferSPI", 1 }, { "MTLResourceSPI", 6 },
		{ "MTLLibrarySPI", 9 }, { "MTLFunctionSPI", 10 }, { "MTLRenderPipelineStateSPI", 11 }, { "MTLDepthStencilState", 14 }, { "MTLFence", 12 },
		{ "MTLBlitCommandEncoder", 13 }, { "MTLBlitCommandEncoderSPI", 13 },
	};
	Class cls[15] = { [SweetMetalDevice class], [SweetMetalBuffer class], [SweetMetalCommandQueue class],
		[SweetMetalCommandBuffer class], [SweetMetalComputeEncoder class], [SweetMetalPipeline class],
		[SweetMetalTexture class], [SweetMetalRenderEncoder class], [SweetMetalSampler class], [SweetMetalLibrary class],
		[SweetMetalFunction class], [SweetMetalRPipe class], [SweetObject class], [SweetMetalBlitEncoder class],
		[SweetMetalDepthState class] };
	char t[120];
	(void)sg_open(&dev);
	for (unsigned i = 0; i < sizeof(list) / sizeof(list[0]); i++) {
		Protocol *p = objc_getProtocol(list[i].proto);
		int ok = p ? class_addProtocol(cls[list[i].on], p) : 0;
		if (p && nprotos < 40) {
			protos[nprotos++] = p;
		}
		if (!ok) {
			snprintf(t, sizeof(t), "SweetMetal: protocol %s %s", list[i].proto, p ? "not added" : "not in this Metal");
			say(t);
		}
	}
	say("SweetMetal: loaded (device, buffers, queue, command buffers, compute, render and blit encoders)");
}
