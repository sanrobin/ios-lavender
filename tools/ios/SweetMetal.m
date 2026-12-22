/*
 * SweetMetal: the plug-in Metal.framework loads for the lavender GPU, step
 * one: a device. How Metal finds it (hakios-metal's window-server/docs,
 * MIT, github.com/oosexgang/hakios-metal, took it apart; this follows the
 * shape of its plugin/HakiosMetal.m): MTLRegisterDevices matches
 * IOAcceleratorES (kernel patches 0138 + 0279, boot-arg sweetmetal=1),
 * reads MetalPluginName (the bundle in /System/Library/Extensions) and
 * MetalPluginClassName, takes the class with -[NSBundle classNamed:],
 * insists on a subclass of its private _MTLDevice, and sends
 * -initWithAcceleratorPort:. MTLAddDevice asserts the protocols MTLDevice
 * and MTLDeviceSPI.
 *
 * Boots 246-250: a class made at run time (objc_allocateClassPair) was
 * never taken: -[NSBundle classNamed:] answers only classes whose image is
 * the bundle's. So the class is compiled here, on _MTLDevice as Metal
 * exports it for its GPU drivers (tools/ios/Metal.tbd), without the SDK:
 * the few declarations it needs are below.
 *
 * Only the test program (sweet-gputest) gets a device: every other process
 * gets nil, as before 0279, so that CoreAnimation and the rest keep their
 * CPU paths until the device can do real work.
 */
#include "sgpu.h"



typedef signed char BOOL;
@class Protocol;
extern Protocol *objc_getProtocol(const char *);
extern int class_addProtocol(Class, Protocol *);
extern const char *sel_getName(SEL);
struct objc_method_description { SEL name; char *types; };
extern struct objc_method_description protocol_getMethodDescription(Protocol *, SEL, BOOL, BOOL);
typedef void (*IMP)(void);
extern BOOL class_addMethod(Class, SEL, IMP, const char *);
extern const char *NSGetSizeAndAlignment(const char *, unsigned long *, unsigned long *);
typedef const struct __CFString *CFStringRef;
extern CFStringRef CFStringCreateWithCString(void *, const char *, uint32_t);
extern const char *getprogname(void);
extern int snprintf(char *, size_t, const char *, ...);
extern int strcmp(const char *, const char *);

__attribute__((objc_root_class))
@interface NSObject {
	Class isa;
}
+ (Class)class;
@end
@interface _MTLDevice : NSObject
- (id)init;
@end

@interface SweetMetalDevice : _MTLDevice
@end

static struct sg_device logdev;         /* HakiosGPU, for the kernel log (and the GPU work later) */
static unsigned int accel;
static CFStringRef name;

static void
say(const char *t)
{
	sg_log(logdev.conn ? &logdev : 0, t);
}

static Protocol *protos[4];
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

@implementation SweetMetalDevice

- (id)initWithAcceleratorPort:(unsigned int)port
{
	char t[120];
	snprintf(t, sizeof(t), "SweetMetal: -initWithAcceleratorPort: %u", port);
	say(t);
	if (strcmp(getprogname(), "sweet-gputest") != 0) {
		return (id)0;           /* see above: only the test program, for now */
	}
	self = [super init];
	accel = port;
	snprintf(t, sizeof(t), "SweetMetal: a device for accelerator port %u (%s), chip %#llx", port,
	    self ? "made" : "_MTLDevice init gave nil", (unsigned long long)logdev.chip);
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

- (uint64_t)registryID
{
	return accel;
}

- (uint64_t)maxBufferLength
{
	return 128ull << 20;    /* HG_MAX_BO_SIZE */
}

/*
 * What Metal asks of the device that nothing answers. As hakios-metal does
 * (MIT; it forwards through NSInvocation): a method of MTLDevice or
 * MTLDeviceSPI that is missing would end the process ("unrecognized
 * selector": -featureProfile was the first, boot 252), so it is answered
 * with zero of its return type, read from the protocol, and logged once
 * (the method is added). What each should really answer is learned from
 * this log, one message at a time.
 */
+ (BOOL)resolveInstanceMethod:(SEL)asked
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
		char r = types[0];
		while (r == 'r' || r == 'n' || r == 'N' || r == 'o' || r == 'O' || r == 'R' || r == 'V') {
			r = *++types;   /* type qualifiers */
		}
		if (r == 'f') {
			imp = (IMP)zero_f;
		} else if (r == 'd') {
			imp = (IMP)zero_d;
		} else if (r == '{') {
			NSGetSizeAndAlignment(types, &size, &align);
			imp = size <= 16 ? (IMP)zero_16 : size == 24 ? (IMP)zero_24 : size == 32 ? (IMP)zero_32 : size == 48 ? (IMP)zero_48 : 0;
		} else {
			imp = (IMP)zero_x;      /* integers, pointers, objects, BOOL, void */
		}
	}
	snprintf(t, sizeof(t), "SweetMetal: asked, not implemented: -%s (%.24s)%s", sel_getName(asked),
	    types ? types : "not in the protocols", imp ? ": zero" : "");
	say(t);
	if (imp == 0) {
		return 0;
	}
	return class_addMethod((Class)self, asked, imp, types);
}

@end

__attribute__((constructor)) static void
sweetmetal_load(void)
{
	char t[120];
	(void)sg_open(&logdev);
	const char *const pnames[] = { "MTLDevice", "MTLDeviceSPI" };
	for (int i = 0; i < 2; i++) {
		Protocol *p = objc_getProtocol(pnames[i]);
		int ok = p ? class_addProtocol((Class)[SweetMetalDevice class], p) : 0;
		if (ok) {
			protos[nprotos++] = p;
		}
		snprintf(t, sizeof(t), "SweetMetal: protocol %s %s", pnames[i], p ? ok ? "declared" : "not added" : "not in this Metal");
		say(t);
	}
	say("SweetMetal: loaded (SweetMetalDevice compiled in the bundle)");
}
