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
#include "turn.h"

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

	if (w == W && h == H && l == L && t == T && r == R && b == B) {         /* the viewfinder of a video: nothing to scale */
		turn(d + Y * ds + X * channels, ds, w, h, first, side ? row : column, side ? column : row, channels);
		return true;
	}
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

static struct { uint32_t n; double first, last; } given;         /* a Live Photo's pictures, for its trace */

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
	const id from = ASK(self, "node");
	if (from != NULL && strcmp(object_getClassName(from), "BWIrisStagingNode") == 0 && b != NULL && CMSampleBufferGetImageBuffer(b) != NULL) {
		given.last = CMTimeGetSeconds(CMSampleBufferGetPresentationTimeStamp(b));
		given.first = given.n++ == 0 ? given.last : given.first;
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

/* with "3": what goes on inside the node that keeps a Live Photo's last seconds */
static void (*iris_render)(id, SEL, CMSampleBufferRef, id), (*iris_close)(id, SEL), (*iris_error)(id, SEL, int, id), (*iris_suspend)(id, SEL, CMTime);
static int (*iris_open)(id, SEL, id), (*iris_enqueue)(id, SEL, id);
static CMSampleBufferRef (*iris_jpeg)(id, SEL, CMSampleBufferRef);

static const void *
inside(id o, const char *name)
{
	const Ivar v = class_getInstanceVariable(object_getClass(o), name);
	return v != NULL ? (const char *)(const void *)o + ivar_getOffset(v) : NULL;
}

static double
seconds_in(id o, const char *name)
{
	const CMTime *t = inside(o, name);
	return t != NULL && (t->flags & 1) && t->timescale != 0 ? (double)t->value / t->timescale : -1;
}

static void
iris_state(id o, const char *what)
{
	char q[200] = "";
	const id *queues = inside(o, "_stagingQueues");
	const CFIndex n = queues != NULL && *queues != NULL ? CFArrayGetCount((CFArrayRef)*queues) : 0;
	for (CFIndex i = 0; i < n && i < 12; i++) {
		const id a = (id)CFArrayGetValueAtIndex((CFArrayRef)*queues, i);
		const bool counts = class_respondsToSelector(object_getClass(a), sel_registerName("count"));
		snprintf(q + strlen(q), sizeof(q) - strlen(q), " %ld", counts ? (long)ASK(a, "count") : -1l);
	}
#define FLAG(n) (inside(o, n) != NULL ? *(const bool *)inside(o, n) : 9)
#define LIST(n) (inside(o, n) != NULL && *(const id *)inside(o, n) != NULL ? (long)ASK(*(const id *)inside(o, n), "count") : -1l)
	note("iris %s: queues%s, valve %d draining %d, suspended %d/%d, ready %d, asked %ld soon %ld, jpeg %d q %.2f r %.2f, trim %d vitality %d; "
	    "ready to give %.3f, buffering %.2f, begin %.3f end %.3f, last picture %.3f\n", what, q, FLAG("_valveOpen"), FLAG("_valveDraining"),
	    FLAG("_stagingSuspended"), FLAG("_flushAndSuspendPending"), FLAG("_readyToReceiveRequests"), LIST("_irisRequestsInFlight"),
	    LIST("_irisRequestsSoonToBeEmitted"), FLAG("_doingJPEGCompression"), (double)*(const float *)inside(o, "_intermediateJPEGCompressionQuality"),
	    (double)*(const float *)inside(o, "_intermediateJPEGCompressionRate"), *(const int *)inside(o, "_trimMethod"), FLAG("_vitalityScoringEnabled"),
	    seconds_in(o, "_readyToEmitPTS"), seconds_in(o, "_bufferingTime"), seconds_in(o, "_beginIrisMovieCaptureTime"),
	    seconds_in(o, "_endIrisMovieCaptureTime"), seconds_in(o, "_lastReceivedVideoTime"));
}

static void
traced_render(id self, SEL s, CMSampleBufferRef b, id input)
{
	static uint32_t n, seen[16];
	const uint32_t i = (uint32_t)(uintptr_t)ASK(input, "index") & 15;
	iris_render(self, s, b, input);
	if (seen[i]++ < 2 || n++ % 150 == 0) {
		char t[40];
		snprintf(t, sizeof(t), "in %u no. %u", i, seen[i]);
		iris_state(self, t);
	}
}

static double
time_of(id o, const char *name)
{
	const Method m = o != NULL ? class_getInstanceMethod(object_getClass(o), sel_registerName(name)) : NULL;
	return m != NULL ? CMTimeGetSeconds(((CMTime (*)(id, SEL))objc_msgSend)(o, sel_registerName(name))) : -2;
}

static int
traced_open(id self, SEL s, id request)
{
	const id *queues = inside(self, "_stagingQueues");
	for (long i = 0; queues != NULL && *queues != NULL && i < CFArrayGetCount((CFArrayRef)*queues) && i < 2; i++) {
		const id q = (id)CFArrayGetValueAtIndex((CFArrayRef)*queues, i);
		const id first = ASK(q, "firstObject"), last = ASK(q, "lastObject");
		note("iris queue %ld: %.3f to %.3f\n", i, first != NULL ? CMTimeGetSeconds(CMSampleBufferGetPresentationTimeStamp((CMSampleBufferRef)first)) : -1,
		    last != NULL ? CMTimeGetSeconds(CMSampleBufferGetPresentationTimeStamp((CMSampleBufferRef)last)) : -1);
	}
	note("iris photo: host time %.3f, time %.3f, now %.3f\n", time_of(request, "stillImageCaptureHostTime"), time_of(request, "stillImageCaptureTime"),
	    (double)clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1e9);
	const int e = iris_open(self, s, request);
	char t[40];
	snprintf(t, sizeof(t), "OPENED %d", e);
	iris_state(self, t);
	return e;
}

static int
traced_enqueue(id self, SEL s, id request)
{
	const int e = iris_enqueue(self, s, request);
	char t[40];
	snprintf(t, sizeof(t), "ASKED %d", e);
	iris_state(self, t);
	return e;
}

static void
traced_close(id self, SEL s)
{
	iris_close(self, s);
	iris_state(self, "CLOSED");
	note("iris: %u pictures given, %.3f to %.3f\n", given.n, given.first, given.last);
	given.n = 0;
}

static void
traced_end(id self, SEL s, CMTime t)
{
	iris_suspend(self, s, t);
	iris_state(self, "END SET");
}

static CMSampleBufferRef
traced_jpeg(id self, SEL s, CMSampleBufferRef b)
{
	static uint32_t n;
	const CMSampleBufferRef j = iris_jpeg(self, s, b);
	if (n++ < 5 || n % 100 == 0) {
		note("iris jpeg %u: %s, %zu bytes\n", n, j != NULL ? "made" : "NONE", j != NULL ? CMSampleBufferGetTotalSampleSize(j) : 0);
	}
	return j;
}

static int (*trim_status)(id, SEL, CMTime);
static CMTime (*trim_begin)(id, SEL, CMTime, CMTime);

static int
traced_status(id self, SEL s, CMTime t)
{
	static uint32_t n;
	static int before = -1;
	const int e = trim_status(self, s, t);
	if (e != before || n++ % 30 == 0) {
		note("trimmer: picture %.3f: %d\n", CMTimeGetSeconds(t), e);
	}
	before = e;
	return e;
}

static CMTime
traced_begin(id self, SEL s, CMTime still, CMTime least)
{
	const CMTime t = trim_begin(self, s, still, least);
	note("trimmer: photo %.3f, earliest %.3f: from %.3f, active %d\n", CMTimeGetSeconds(still), CMTimeGetSeconds(least), CMTimeGetSeconds(t),
	    *(const bool *)inside(self, "_haveCaptureMotionDelta"));
	return t;
}

static void
traced_message(id self, SEL s, int e, id text)
{
	static uint32_t n;
	char c[300] = "";
	if (text != NULL && n++ < 60) {
		(void)CFStringGetCString((CFStringRef)text, c, sizeof(c), kCFStringEncodingUTF8);
		note("limited error %d: %s\n", e, c);
	}
	iris_error(self, s, e, text);
}

/* a graph that cannot be built: which step says no, and why */
static bool (*graph_add)(id, SEL, id, id *), (*graph_connect)(id, SEL, id, id, id), (*graph_resolve)(id, SEL, id *), (*graph_commit)(id, SEL, long long, id *);

static void
refused(const char *what, id who, const id *why)
{
	char c[400] = "";
	if (why != NULL && *why != NULL) {
		const CFStringRef t = CFCopyDescription((CFTypeRef)*why);
		(void)CFStringGetCString(t, c, sizeof(c), kCFStringEncodingUTF8);
		CFRelease(t);
	}
	note("graph: %s %s REFUSED: %s\n", what, who != NULL ? object_getClassName(who) : "", c);
}

static bool
traced_add(id self, SEL s, id node, id *why)
{
	const bool ok = graph_add(self, s, node, why);
	if (!ok) {
		refused("node", node, why);
	}
	return ok;
}

static bool
traced_connect(id self, SEL s, id from, id to, id stage)
{
	const bool ok = graph_connect(self, s, from, to, stage);
	if (!ok) {
		refused("a connection from", from != NULL ? ASK(from, "node") : NULL, NULL);
		refused("... to", to != NULL ? ASK(to, "node") : NULL, NULL);
	}
	return ok;
}

static bool
traced_resolve(id self, SEL s, id *why)
{
	const bool ok = graph_resolve(self, s, why);
	if (!ok) {
		refused("formats", NULL, why);
	}
	return ok;
}

static bool
traced_commit(id self, SEL s, long long number, id *why)
{
	const bool ok = graph_commit(self, s, number, why);
	if (!ok) {
		refused("all", NULL, why);
	}
	return ok;
}

static void
iris(void)
{
	const struct { const char *in, *name; IMP new; void *old; } t[] = {
		{ "BWIrisStagingNode", "renderSampleBuffer:forInput:", (IMP)traced_render, &iris_render },
		{ "BWIrisStagingNode", "openValveWithIrisRequest:", (IMP)traced_open, &iris_open },
		{ "BWIrisStagingNode", "enqueueIrisRequest:", (IMP)traced_enqueue, &iris_enqueue },
		{ "BWIrisStagingNode", "closeValve", (IMP)traced_close, &iris_close },
		{ "BWIrisStagingNode", "setEndIrisMovieCaptureTime:", (IMP)traced_end, &iris_suspend },
		{ "BWIntermediateJPEGCompressor", "newJPEGSampleBufferFromUncompressedSampleBuffer:", (IMP)traced_jpeg, &iris_jpeg },
		{ "FigIrisAutoTrimmer", "emissionStatusForHostPTS:", (IMP)traced_status, &trim_status },
		{ "FigIrisAutoTrimmer", "beginTrimmingForStillImageHostPTS:minimumPTS:", (IMP)traced_begin, &trim_begin },
		{ "BWGraph", "addNode:error:", (IMP)traced_add, &graph_add },
		{ "BWGraph", "connectOutput:toInput:pipelineStage:", (IMP)traced_connect, &graph_connect },
		{ "BWGraph", "_resolveFormats:", (IMP)traced_resolve, &graph_resolve },
		{ "BWGraph", "commitConfigurationWithID:error:", (IMP)traced_commit, &graph_commit },
		{ "BWLimitedGMErrorLogger", "logErrorNumber:errorString:", (IMP)traced_message, &iris_error },
	};
	for (uint32_t i = 0; i < sizeof(t) / sizeof(t[0]); i++) {
		const Class c = objc_getClass(t[i].in);
		const Method m = c != NULL ? class_getInstanceMethod(c, sel_registerName(t[i].name)) : NULL;
		if (m != NULL) {
			*(IMP *)t[i].old = method_getImplementation(m);
			method_setImplementation(m, t[i].new);
		}
		note("%s %s\n", t[i].name, m != NULL ? "is traced" : "is not there");
	}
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
	if (c == NULL || (on != '1' && on != '3')) {
		return;
	}
	if (on == '3') {
		iris();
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

/*
 * A Live Photo's last 1.5 seconds wait in BWIrisStagingNode, as JPEGs made by a part of Apple's chip: here every one failed, nothing
 * was kept and no movie came (-16958). Created with no quality and no rate the node keeps the pictures as they are. The pipeline's
 * builder always chooses JPEG and notes that for the nodes behind (one that makes pictures of the JPEGs again); it has no setting,
 * so the instruction that notes it writes 0 here, if the code around it is the known one (build 20H392).
 */
typedef id (*staging_init)(id, SEL, unsigned long, unsigned long, unsigned long, int, bool, bool, bool, bool, float, bool, int, bool, bool,
    float, float, int, id, id, id);
static staging_init staging;

static id
plain_staging(id self, SEL s, unsigned long video, unsigned long audio, unsigned long metadata, int trim, bool vitality, bool device_over, bool over,
    bool depth, float overscan, bool adjuster, int preloading, bool reconstruction, bool relighting, float quality, float rate, int lossy,
    id folder, id cameras, id delegate)
{
	note("Live Photo: %lu video, %lu sound, %lu other; JPEG quality %.2f, rate %.2f: none; trimming %d\n", video, audio, metadata,
	    (double)quality, (double)rate, trim);
	return staging(self, s, video, audio, metadata, trim, vitality, device_over, over, depth, overscan, adjuster, preloading, reconstruction,
	    relighting, 0, 0, lossy, folder, cameras, delegate);
}

/*
 * In good light a photo comes 1.2 s after its moment (the sensor changes its mode, 12 million points are developed), when the node has
 * thrown the seconds before it away: it keeps 1.5 s and three pictures' time. Here three are LATE more, and as many buffers. The
 * movie has 20 pictures a second at most, so that this takes no more memory than the usual 30 without it.
 */
#define PER_SECOND 20
#define LATE       26
static void (*real_buffering)(id, SEL, CMTime), (*real_duration)(id, SEL, CMTime);
static CMTime (*real_movie_duration)(id, SEL);

static void
reserve(id self)
{
	const id in = ASK(ASK(self, "inputs"), "firstObject");
	const int n = in != NULL ? (int)(intptr_t)ASK(in, "retainedBufferCount") : 0;
	if (n > 0) {
		((void (*)(id, SEL, int))objc_msgSend)(in, sel_registerName("setRetainedBufferCount:"), n + LATE);
		note("Live Photo: %d buffers and %d\n", n, LATE);
	}
}

static void
buffering(id self, SEL s, CMTime t)
{
	real_buffering(self, s, t);
	reserve(self);
}

static void
duration(id self, SEL s, CMTime t)
{
	real_duration(self, s, t);
	reserve(self);
}

static CMTime
movie_duration(id self, SEL s)
{
	const CMTime t = real_movie_duration(self, s), least = CMTimeMake(1, PER_SECOND);
	return (t.flags & kCMTimeFlags_Valid) != 0 && CMTimeCompare(t, least) < 0 ? least : t;
}

static kern_return_t
instruction(uint32_t *at, uint32_t new)
{
	const vm_address_t page = (vm_address_t)at & ~(vm_address_t)(vm_page_size - 1);
	kern_return_t e = vm_protect(mach_task_self(), page, vm_page_size, 0, VM_PROT_READ | VM_PROT_WRITE | VM_PROT_COPY);
	if (e == 0) {
		*at = new;
		e = vm_protect(mach_task_self(), page, vm_page_size, 0, VM_PROT_READ | VM_PROT_EXECUTE);
		sys_icache_invalidate(at, 4);
	}
	return e;
}

static void *
replace(const char *in, const char *name, IMP new)
{
	const Class c = objc_getClass(in);
	const Method m = c != NULL ? class_getInstanceMethod(c, sel_registerName(name)) : NULL;
	return m != NULL ? (void *)method_setImplementation(m, new) : NULL;
}

static void
live_photo(void)
{
	const Class c = objc_getClass("BWIrisStagingNode");
	const Method m = c != NULL ? class_getInstanceMethod(c, sel_registerName("initWithNumberOfVideoInputs:numberOfAudioInputs:"
	    "numberOfMetadataInputs:autoTrimMethod:vitalityScoringEnabled:captureDeviceHasOverCaptureEnabled:overCaptureEnabled:depthEnabled:"
	    "videoStabilizationOverscanOverride:sequenceAdjusterEnabled:visMotionMetadataPreloadingMode:frameReconstructionEnabled:"
	    "subjectRelightingEnabled:intermediateJPEGCompressionQuality:intermediateJPEGCompressionRate:maxLossyCompressionLevel:"
	    "temporaryMovieDirectoryURL:cameraInfoByPortType:irisRequestDelegate:")) : NULL;
	static const uint32_t known[] = { 0xbd4f8100, 0x1e2703e1, 0x1e201c29, 0x1a9fd7e8, 0x1e202128, 0x1a9fd7e9, 0x2a090108, 0xb9006a68 };
	uint32_t *at = m != NULL ? (uint32_t *)((uintptr_t)method_getImplementation(m) - 0x1a20658e0 + 0x1a202a374) : NULL;
	kern_return_t e = at != NULL && memcmp(at, known, sizeof(known)) == 0 ? 0 : -1;
	e = e != 0 ? e : instruction(at + sizeof(known) / 4 - 1, 0xb9006a7f);                   /* str wzr, [x19, #0x68] */
	if (e == 0) {
		staging = (staging_init)method_setImplementation(m, (IMP)plain_staging);
		at += (0x1a1ef4fa8 - 0x1a202a374) / 4;                          /* mov w1, #3: how many pictures' time more */
		if (at[0] == 0x52800061 && at[-1] == 0x9102c3e0 && instruction(at, 0x52800001 | (3 + LATE) << 5) == 0) {
			real_movie_duration = (CMTime (*)(id, SEL))replace("FigCaptureIrisSinkConfiguration", "irisMovieVideoFrameDuration", (IMP)movie_duration);
			real_buffering = (void (*)(id, SEL, CMTime))replace("BWIrisStagingNode", "setBufferingTime:", (IMP)buffering);
			real_duration = (void (*)(id, SEL, CMTime))replace("BWIrisStagingNode", "setTargetFrameDuration:", (IMP)duration);
			note("Live Photo keeps %d pictures more\n", LATE);
		}
	}
	note("Live Photo's waiting pictures: %s\n", e == 0 ? "plain" : "not as expected");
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
	live_photo();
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
