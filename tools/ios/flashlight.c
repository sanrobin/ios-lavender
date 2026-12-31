/*
 * sweet-flashlight.dylib, in SpringBoard only (device tree: /baseband "sweet-inserted" and "sweet-var-SpringBoard").
 *
 * iOS's flashlight button asks AVFlashlight, which asks the camera server, which wants the whole camera chip of an iPhone X. This phone
 * has only a flash LED on its power chip, which the kernel drives (AppleH10CamIn's stand-in, SweetCamIn.cpp). So AVFlashlight answers
 * for itself here: there is a flashlight, it is ready, and its level goes to the kernel as the camera chip's own torch commands.
 */
#include <dlfcn.h>
#include <math.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include "linear.h"     /* the wallpaper's blurred copies: behind the call screen it was black */

#define OP_TORCH_ON     0x605   /* SetTorchManualLevel: channel, level */
#define OP_TORCH_OFF    0x602   /* DisableTorch: channel */
#define MOST            100.0f  /* of the level the kernel knows, 1 to 100 */

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static io_connect_t cam;
static float level;             /* one LED: one level for every AVFlashlight */

static bool
torch(float to)
{
	struct { uint32_t zero; uint16_t op, pad; uint32_t channel, level; } c = { 0 };
	if (cam == 0) {
		io_service_t s = IOServiceGetMatchingService(0, IOServiceMatching("AppleH10CamIn"));
		if (s == 0) {
			return false;
		}
		kern_return_t k = IOServiceOpen(s, mach_task_self(), 0, &cam);
		IOObjectRelease(s);
		if (k != KERN_SUCCESS) {
			cam = 0;
			return false;
		}
	}
	c.op = to > 0 ? OP_TORCH_ON : OP_TORCH_OFF;
	c.level = to > 0 ? (uint32_t)fmaxf(1, roundf(to * MOST)) : 0;
	uint64_t in[4] = { (uint64_t)(uintptr_t)&c, to > 0 ? 16 : 12, 0, (uint64_t)-1 };
	return IOConnectCallScalarMethod(cam, 10, in, 4, NULL, NULL) == KERN_SUCCESS;
}

static void
tell(id self, const char *when)
{
	((void (*)(id, SEL, CFStringRef))objc_msgSend)(self, sel_registerName(when), CFSTR("flashlightLevel"));
}

static bool
set(id self, float to)
{
	to = to > 1 ? 1 : to > 0 ? to : 0;
	if (to == level) {
		return true;            /* the slider repeats itself while a finger is on it */
	}
	tell(self, "willChangeValueForKey:");
	pthread_mutex_lock(&lock);
	bool ok = torch(to);
	if (ok) {
		level = to;
	}
	pthread_mutex_unlock(&lock);
	tell(self, "didChangeValueForKey:");
	return ok;
}

static BOOL yes(id self, SEL s) { (void)self; (void)s; return YES; }
static BOOL no(id self, SEL s) { (void)self; (void)s; return NO; }
static void nothing(id self, SEL s) { (void)self; (void)s; }
static float get_level(id self, SEL s) { (void)self; (void)s; return level; }
static void power_off(id self, SEL s) { (void)s; (void)set(self, 0); }

static BOOL
set_level(id self, SEL s, float to, id *error)
{
	(void)s;
	if (error) {
		*error = nil;
	}
	return set(self, to);
}

static BOOL
power_on(id self, SEL s, id *error)
{
	(void)self;                     /* only gets a camera chip ready (at a finger's touch): no light yet */
	(void)s;
	if (error) {
		*error = nil;
	}
	return YES;
}

static id
start(id self, SEL s)
{
	struct objc_super up = { self, objc_getClass("NSObject") };
	return ((id (*)(struct objc_super *, SEL))objc_msgSendSuper)(&up, s);
}

static void
end(id self, SEL s)
{
	struct objc_super up = { self, objc_getClass("NSObject") };
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&up, s);
}

static void
put(Class c, const char *name, void *f)
{
	Method m = class_getInstanceMethod(c, sel_registerName(name));
	if (m) {
		class_replaceMethod(c, sel_registerName(name), (IMP)f, method_getTypeEncoding(m));
	}
}

__attribute__((constructor)) static void
sweet_flashlight(void)
{
	(void)linear_pictures();
	(void)dlopen("/System/Library/PrivateFrameworks/AVFCapture.framework/AVFCapture", RTLD_LAZY);
	Class c = objc_getClass("AVFlashlight");
	if (c == Nil) {
		return;
	}
	put(object_getClass((id)c), "hasFlashlight", yes);
	put(c, "init", start);
	put(c, "dealloc", end);
	put(c, "_setupFlashlight", nothing);
	put(c, "_teardownFlashlight", nothing);
	put(c, "_reconnectToServer", nothing);
	put(c, "isAvailable", yes);
	put(c, "isOverheated", no);
	put(c, "flashlightLevel", get_level);
	put(c, "setFlashlightLevel:withError:", set_level);
	put(c, "turnPowerOnWithError:", power_on);
	put(c, "turnPowerOff", power_off);
}
