/*
 * sweet-camfix.dylib, in mediaserverd only (device tree: /baseband "sweet-inserted" and "sweet-var-mediaserverd").
 *
 * The camera's pictures are turned, cut and scaled for the screen by VideoToolbox's rotation session, which needs Apple's scaler
 * chip; there is none, and it has no other way for a part of a picture (zoom). That function's start becomes a jump to the one here,
 * for 8-bit 4:2:0 pictures in two planes, whole ones too (VideoToolbox's function for those ends there).
 *
 * The node for the small pictures of the filters wants a Metal filter object and uses it unchecked. This service has no Metal
 * device (with one, its portrait and depth parts abort: they know Apple's GPUs only), so the node's preparation is left out.
 *
 * The microphone's node fills gaps between packets with silence. It takes the gap as an unsigned number of clock ticks: a packet
 * a little early makes 2^64 less a few, which becomes negative nanoseconds with an iPhone's clock (125/3) and is ignored, but
 * 1.5e18 ns with a clock of 19.2 MHz (625/12): gigabytes of zeros were written. Its own switch turns the filling off.
 */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreVideo/CoreVideo.h>
#include <VideoToolbox/VideoToolbox.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <objc/runtime.h>
#include <unistd.h>
#include <fcntl.h>
#include <objc/message.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#define LOG "/private/var/sweet-mediaserverd.log"
#include "hook.h"
#include "scale.h"

extern OSStatus VTPixelRotationSessionRotateSubImage(VTPixelRotationSessionRef, CVPixelBufferRef, CGRect, CVPixelBufferRef, CGRect);

#define NO_WAY (-12914)                                 /* kVTPixelRotationNotSupportedErr */

static bool
two_planes(CVPixelBufferRef b)
{
	const OSType t = CVPixelBufferGetPixelFormatType(b);
	return t == kCVPixelFormatType_420YpCbCr8BiPlanarFullRange || t == kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange;
}

static bool
set(VTPixelRotationSessionRef s, CFStringRef key)
{
	CFTypeRef v = NULL;
	const bool on = VTSessionCopyProperty(s, key, NULL, &v) == 0 && v != NULL && CFEqual(v, kCFBooleanTrue);
	if (v != NULL) {
		CFRelease(v);
	}
	return on;
}

static int
angle(VTPixelRotationSessionRef s)
{
	CFTypeRef v = NULL;
	int a = 0;
	if (VTSessionCopyProperty(s, kVTPixelRotationPropertyKey_Rotation, NULL, &v) == 0 && v != NULL) {
		a = CFEqual(v, kVTRotation_CW90) ? 90 : CFEqual(v, kVTRotation_180) ? 180 : CFEqual(v, kVTRotation_CCW90) ? 270 : 0;
		CFRelease(v);
	}
	return a;
}

/* w x h points to t, in small squares: the next point of a line is dx bytes on in s, the next line dy */
static void
turn(uint8_t *t, size_t tstride, uint32_t w, uint32_t h, const uint8_t *s, ptrdiff_t dx, ptrdiff_t dy, uint32_t channels)
{
	enum { N = 32 };
	for (uint32_t Y = 0; Y < h; Y += N) {
		for (uint32_t X = 0; X < w; X += N) {
			const uint32_t x1 = X + N < w ? X + N : w, y1 = Y + N < h ? Y + N : h;
			for (uint32_t y = Y; y < y1; y++) {
				const uint8_t *p = s + (ptrdiff_t)y * dy + (ptrdiff_t)X * dx;
				if (channels == 1) {
					uint8_t *o = t + y * tstride;
					for (uint32_t x = X; x < x1; x++, p += dx) {
						o[x] = *p;
					}
				} else {
					uint16_t *o = (uint16_t *)(t + y * tstride);
					for (uint32_t x = X; x < x1; x++, p += dx) {
						o[x] = *(const uint16_t *)p;
					}
				}
			}
		}
	}
}

static bool
plane(CVPixelBufferRef src, CGRect from, CVPixelBufferRef dst, CGRect to, int turned, bool fh, bool fv, uint32_t n)
{
	static uint8_t *room;                           /* the turned part of the picture; used under the lock */
	static size_t room_size;
	const double q = n ? 0.5 : 1;                   /* the colours' plane is half as wide and high */
	const uint32_t channels = n + 1;
	const uint8_t *s = CVPixelBufferGetBaseAddressOfPlane(src, n);
	uint8_t *d = CVPixelBufferGetBaseAddressOfPlane(dst, n);
	const ptrdiff_t ss = (ptrdiff_t)CVPixelBufferGetBytesPerRowOfPlane(src, n);
	const size_t ds = CVPixelBufferGetBytesPerRowOfPlane(dst, n);
	const double sw = CVPixelBufferGetWidthOfPlane(src, n), sh = CVPixelBufferGetHeightOfPlane(src, n);
	const double dw = CVPixelBufferGetWidthOfPlane(dst, n), dh = CVPixelBufferGetHeightOfPlane(dst, n);
	const double l = from.origin.x * q, t = from.origin.y * q, r = l + from.size.width * q, b = t + from.size.height * q;
	const uint32_t X = (uint32_t)(to.origin.x * q), Y = (uint32_t)(to.origin.y * q);
	const uint32_t W = (uint32_t)(to.size.width * q), H = (uint32_t)(to.size.height * q);

	if (s == NULL || d == NULL || !(l >= 0 && t >= 0 && r <= sw && b <= sh) || W == 0 || H == 0 || X + W > dw || Y + H > dh) {
		return false;
	}
	const uint32_t L = (uint32_t)l, T = (uint32_t)t, R = (uint32_t)__builtin_ceil(r), B = (uint32_t)__builtin_ceil(b);
	const uint32_t cw = R - L, ch = B - T;
	const bool side = turned == 90 || turned == 270;
	const uint32_t w = side ? ch : cw, h = side ? cw : ch;
	const ptrdiff_t px = channels;
	/* where the turned picture's first point is, and the way along its lines and down */
	bool right = turned == 0 || turned == 270, down = turned == 0 || turned == 90;  /* of the source: columns and lines forward */
	if (side) {                                     /* along a line of the turned picture go the source's lines */
		down = turned == 270;
		right = turned == 90;
	}
	if (fh) {
		*(side ? &down : &right) ^= true;
	}
	if (fv) {
		*(side ? &right : &down) ^= true;
	}
	const uint8_t *first = s + (ptrdiff_t)(down ? T : B - 1) * ss + (ptrdiff_t)(right ? L : R - 1) * px;
	const ptrdiff_t column = right ? px : -px, row = down ? ss : -ss;
	const double before_x = right ? l - L : R - r, before_y = down ? t - T : B - b;
	const double cutx = side ? before_y : before_x, cuty = side ? before_x : before_y;
	const double kx = (side ? b - t : r - l) / W, ky = (side ? r - l : b - t) / H;
	const uint8_t *in = first;
	size_t stride = (size_t)ss;

	if (side || !right || !down) {
		stride = (w * channels + 63) & ~63ul;
		if (room_size < stride * h) {
			free(room);
			room = malloc(stride * h);
			room_size = room != NULL ? stride * h : 0;
		}
		if (room == NULL) {
			return false;
		}
		turn(room, stride, w, h, first, side ? row : column, side ? column : row, channels);
		in = room;
	}
	scale(d + Y * ds + X * channels, ds, W, H, in, stride, w, h, (int32_t)((cutx + kx / 2 - 0.5) * 65536),
	    (int32_t)((cuty + ky / 2 - 0.5) * 65536), (uint32_t)(kx * 65536), (uint32_t)(ky * 65536), channels);
	return true;
}

static OSStatus
rotate_sub(VTPixelRotationSessionRef s, CVPixelBufferRef src, CGRect from, CVPixelBufferRef dst, CGRect to)
{
	static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
	static uint32_t count;
	bool done = false;

	if (s == NULL || src == NULL || dst == NULL) {
		return NO_WAY;
	}
	const OSType f = CVPixelBufferGetPixelFormatType(src), g = CVPixelBufferGetPixelFormatType(dst);
	if (!two_planes(src) || f != g) {
		static uint32_t strange;
		if (strange++ < 20) {
			note("not done: %zux%zu of kind %08x -> %zux%zu of kind %08x\n", CVPixelBufferGetWidth(src), CVPixelBufferGetHeight(src), f,
			    CVPixelBufferGetWidth(dst), CVPixelBufferGetHeight(dst), g);
		}
		return NO_WAY;
	}
	const int turned = angle(s);
	const bool fh = set(s, kVTPixelRotationPropertyKey_FlipHorizontalOrientation), fv = set(s, kVTPixelRotationPropertyKey_FlipVerticalOrientation);
	const uint64_t t0 = mach_absolute_time();
	if (CVPixelBufferLockBaseAddress(src, kCVPixelBufferLock_ReadOnly) == 0) {
		if (CVPixelBufferLockBaseAddress(dst, 0) == 0) {
			pthread_mutex_lock(&lock);
			done = plane(src, from, dst, to, turned, fh, fv, 0) && plane(src, from, dst, to, turned, fh, fv, 1);
			pthread_mutex_unlock(&lock);
			CVPixelBufferUnlockBaseAddress(dst, 0);
		}
		CVPixelBufferUnlockBaseAddress(src, kCVPixelBufferLock_ReadOnly);
	}
	if (!done) {
		static uint32_t refused;
		if (refused++ < 20) {
			note("not done: %.3fx%.3f at %.3f,%.3f of %zux%zu -> %.3fx%.3f at %.3f,%.3f of %zux%zu, %d degrees\n",
			    from.size.width, from.size.height, from.origin.x, from.origin.y, CVPixelBufferGetWidth(src), CVPixelBufferGetHeight(src),
			    to.size.width, to.size.height, to.origin.x, to.origin.y, CVPixelBufferGetWidth(dst), CVPixelBufferGetHeight(dst), turned);
		}
		return NO_WAY;
	}
	CVBufferPropagateAttachments(src, dst);
	if (count++ % 300 == 0) {
		mach_timebase_info_data_t b;
		mach_timebase_info(&b);
		note("picture %u: %.0fx%.0f at %.0f,%.0f -> %.0fx%.0f, %d degrees, flips %d %d: %llu us\n", count,
		    from.size.width, from.size.height, from.origin.x, from.origin.y, to.size.width, to.size.height, turned, fh, fv,
		    (mach_absolute_time() - t0) * b.numer / b.denom / 1000);
	}
	return 0;
}

static void (*real_prepare)(id, SEL), (*parent_prepare)(id, SEL);
static Ivar filter;

static void
prepare(id self, SEL s)
{
	if (object_getIvar(self, filter) == NULL) {
		static bool told;
		if (!told) {
			note("no pictures of the filters: no Metal here\n");
			told = true;
		}
		parent_prepare(self, s);
		return;
	}
	real_prepare(self, s);
}

static void (*mic_prepare)(id, SEL);
static ptrdiff_t no_filling;

static void
microphone(id self, SEL s)
{
	((uint8_t *)(void *)self)[no_filling] = 1;
	mic_prepare(self, s);
}

#define ASK(o, name) ((o) != NULL ? ((id (*)(id, SEL))objc_msgSend)((o), sel_registerName(name)) : NULL)

/*
 * A photo's noise reduction (BWGNRNode, GNR.videoprocessor) is a Metal program: without a device it takes the picture and never
 * gives one back. The picture goes on as it came.
 */
static void
unfiltered(id self, SEL s, CMSampleBufferRef b, id input)
{
	(void)s; (void)input;
	const id out = ASK(self, "output");
	if (out != NULL && b != NULL) {
		((void (*)(id, SEL, CMSampleBufferRef))objc_msgSend)(out, sel_registerName("emitSampleBuffer:"), b);
	}
}

/* with "1" in /private/var/sweet-camfix-trace on the card: a photo's way through CMCapture's nodes, errors and dropped pictures */
static void (*emit_sample)(id, SEL, CMSampleBufferRef), (*emit_error)(id, SEL, id), (*emit_dropped)(id, SEL, id);

static void
step(id out, const char *what, CMSampleBufferRef b)
{
	const id to = ASK(ASK(ASK(out, "consumer"), "input"), "node"), from = ASK(out, "node");
	const CVImageBufferRef i = b != NULL ? CMSampleBufferGetImageBuffer(b) : NULL;
	note("%s %s -> %s, %zux%zu\n", what, from != NULL ? object_getClassName(from) : "?",
	    to != NULL ? object_getClassName(to) : "nobody", i != NULL ? CVPixelBufferGetWidth(i) : 0, i != NULL ? CVPixelBufferGetHeight(i) : 0);
}

static void
traced_sample(id self, SEL s, CMSampleBufferRef b)
{
	/* every way: its first pictures and each 100th */
	static struct { id out; uint32_t n; } ways[64];
	uint32_t i = 0;
	while (i < 64 && ways[i].out != self && ways[i].out != NULL) {
		i++;
	}
	if (i < 64) {
		ways[i].out = self;
		if (ways[i].n++ < 2 || ways[i].n % 100 == 0) {
			char t[40];
			snprintf(t, sizeof(t), "%u:", ways[i].n);
			step(self, t, b);
		}
	}
	if (b != NULL && CMGetAttachment(b, CFSTR("BWStillImageCaptureSettings"), NULL) != NULL) {
		step(self, "photo", b);
	}
	emit_sample(self, s, b);
}

static void
traced_error(id self, SEL s, id e)
{
	step(self, "ERROR", NULL);
	CFStringRef t = CFCopyDescription((CFTypeRef)e);
	char c[300] = "";
	(void)CFStringGetCString(t, c, sizeof(c), kCFStringEncodingUTF8);
	note("  %s\n", c);
	CFRelease(t);
	emit_error(self, s, e);
}

static void
traced_dropped(id self, SEL s, id d)
{
	static uint32_t n;
	if (n++ < 40 || n % 100 == 0) {
		step(self, "dropped", NULL);
	}
	emit_dropped(self, s, d);
}

/*
 * with "2" there: CMCapture's own messages too. They are switched by words in its data (places of build 20H392) and go through
 * fig_log_emit(stream, level, kind, pack, size, more).
 */
static char *(*compose)(const void *, size_t, char *, size_t);

static void
emitted(uint64_t a, uint32_t b, uint32_t c, const void *pack, size_t size, uint64_t d)
{
	char t[1200] = "";
	(void)a; (void)b; (void)c; (void)d;
	if (compose != NULL) {
		(void)compose(pack, size, t, sizeof(t));
	}
	note("%s\n", t);
}

static void
messages(void)
{
	static const uint16_t words[] = { 0x210 };        /* BWIrisStagingNode */
	const uintptr_t slide = (uintptr_t)VTPixelRotationSessionRotateSubImage - 0x194ee453c;
	const void *emit = dlsym(RTLD_DEFAULT, "fig_log_emit");
	compose = (char *(*)(const void *, size_t, char *, size_t))dlsym(RTLD_DEFAULT, "os_log_pack_compose");
	for (uint32_t i = 0; i < sizeof(words) / 2; i++) {
		*(volatile uint32_t *)(slide + 0x1dd5ea000 + words[i]) = 1;
	}
	emit = emit != NULL ? emit : (const void *)(slide + 0x191633e40);
	note("CMCapture's messages: %d, %s\n", hook(emit, (const void *)emitted), compose != NULL ? "in words" : "no words");
}

static void
trace(void)
{
	const Class c = objc_getClass("BWNodeOutput");
	char on = 0;
	const int f = open("/private/var/sweet-camfix-trace", O_RDONLY);
	if (f >= 0) {
		(void)read(f, &on, 1);
		close(f);
	}
	if (c == NULL || (on != '1' && on != '2')) {
		return;
	}
	if (on == '2') {
		messages();
	}
	const struct { const char *name; IMP new; void *old; } t[] = {
		{ "emitSampleBuffer:", (IMP)traced_sample, &emit_sample }, { "emitNodeError:", (IMP)traced_error, &emit_error },
		{ "emitDroppedSample:", (IMP)traced_dropped, &emit_dropped },
	};
	for (uint32_t i = 0; i < 3; i++) {
		const Method m = class_getInstanceMethod(c, sel_registerName(t[i].name));
		if (m != NULL) {
			*(IMP *)t[i].old = method_getImplementation(m);
			method_setImplementation(m, t[i].new);
		}
	}
	note("photos are traced\n");
}

/*
 * Steadying a video (BWVISNode) is a program for Apple's GPU and wants each picture with the movement the camera processor measured
 * meanwhile: recordings waited for it for ever. No connection asks for it, no format offers it.
 */
static int
none(id self, SEL s)
{
	(void)self; (void)s;
	return 0;
}

static void
unsteady(void)
{
	const struct { const char *name, *method; } t[] = {
		{ "FigVideoCaptureConnectionConfiguration", "videoStabilizationMethod" }, { "FigVideoCaptureConnectionConfiguration", "videoStabilizationType" },
		{ "FigCaptureSourceVideoFormat", "isStabilizationModeSupported:" }, { "FigCaptureSourceVideoFormat", "isIrisVideoStabilizationSupported" },
	};
	for (uint32_t i = 0; i < 4; i++) {
		const Class c = objc_getClass(t[i].name);
		const Method m = c != NULL ? class_getInstanceMethod(c, sel_registerName(t[i].method)) : NULL;
		if (m != NULL) {
			method_setImplementation(m, (IMP)none);
		}
		note("%s %s\n", t[i].method, m != NULL ? "is 0" : "is not there");
	}
}

/*
 * For a video the turned picture on the screen is wanted in ten bits, packed ('p420', the iPhone X's screen). The camera gives eight
 * bits and the scaling here makes no others: every such picture was dropped and the screen stood still. Other kinds are left out.
 */
static void (*wish)(id, SEL, CFArrayRef);

static void
eight_bits(id self, SEL s, CFArrayRef kinds)
{
	const int32_t mine[] = { kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange, kCVPixelFormatType_420YpCbCr8BiPlanarFullRange };
	CFMutableArrayRef a = CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks);
	bool ten = false;
	for (CFIndex i = 0; kinds != NULL && i < CFArrayGetCount(kinds); i++) {
		const CFNumberRef n = CFArrayGetValueAtIndex(kinds, i);
		int32_t v = 0;
		(void)CFNumberGetValue(n, kCFNumberSInt32Type, &v);
		if (v == 'p420' || v == 'pf20' || v == 'x420' || v == 'xf20') {
			ten = true;
		} else {
			CFArrayAppendValue(a, n);
		}
	}
	for (uint32_t i = 0; ten && i < 2; i++) {
		const CFNumberRef n = CFNumberCreate(NULL, kCFNumberSInt32Type, &mine[i]);
		if (!CFArrayContainsValue(a, CFRangeMake(0, CFArrayGetCount(a)), n)) {
			CFArrayAppendValue(a, n);
		}
		CFRelease(n);
	}
	wish(self, s, ten ? a : kinds);
	CFRelease(a);
}

/* the classes are there when CMCapture is; asked again until then */
static void
filters(void *times)
{
	const SEL s = sel_registerName("prepareForCurrentConfigurationToBecomeLive");
	const Class mic = objc_getClass("BWAudioSourceNode");
	const Class c = objc_getClass("BWMultiFilterThumbnailNode");
	if (c == NULL) {
		if ((uintptr_t)times < 60) {
			dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC), dispatch_get_global_queue(0, 0),
			    (void *)((uintptr_t)times + 1), filters);
		}
		return;
	}
	trace();
	unsteady();
	const Class turner = objc_getClass("BWPixelTransferNode");
	const Method k = turner != NULL ? class_getInstanceMethod(turner, sel_registerName("setPreferredOutputPixelFormats:")) : NULL;
	if (k != NULL) {
		wish = (void (*)(id, SEL, CFArrayRef))method_getImplementation(k);
		method_setImplementation(k, (IMP)eight_bits);
	}
	note("ten bits for the screen are %s\n", k != NULL ? "left out" : "not as expected");
	const Class gnr = objc_getClass("BWGNRNode");
	const Method reduce = gnr != NULL ? class_getInstanceMethod(gnr, sel_registerName("renderSampleBuffer:forInput:")) : NULL;
	if (reduce != NULL) {
		class_replaceMethod(gnr, sel_registerName("renderSampleBuffer:forInput:"), (IMP)unfiltered, method_getTypeEncoding(reduce));
	}
	const Ivar gap = mic != NULL ? class_getInstanceVariable(mic, "_silenceFramesFillingDisabled") : NULL;
	if (gap != NULL) {
		no_filling = ivar_getOffset(gap);
		mic_prepare = (void (*)(id, SEL))class_getMethodImplementation(mic, s);
		class_replaceMethod(mic, s, (IMP)microphone, "v16@0:8");
	}
	note("the microphone's node: %s\n", gap != NULL ? "no silence for gaps" : "not as expected");
	const Method m = class_getInstanceMethod(c, s);
	filter = class_getInstanceVariable(c, "_filter");
	parent_prepare = (void (*)(id, SEL))class_getMethodImplementation(class_getSuperclass(c), s);
	if (m != NULL && filter != NULL && parent_prepare != NULL) {
		real_prepare = (void (*)(id, SEL))method_getImplementation(m);
		method_setImplementation(m, (IMP)prepare);
	}
	note("the filters' node: %s\n", real_prepare != NULL ? "guarded" : "not as expected");
}

extern void sweet_venc(void);                            /* venc.c: the video encoder */

__attribute__((constructor)) static void
sweet_camfix(void)
{
	filters(NULL);
	sweet_venc();
	note("turning and scaling: %d\n", hook((const void *)VTPixelRotationSessionRotateSubImage, (const void *)rotate_sub));
}
