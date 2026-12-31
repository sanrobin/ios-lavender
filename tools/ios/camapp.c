/*
 * sweet-camapp.dylib, in the Camera app (device tree: /baseband "sweet-inserted" and "sweet-var-Camera").
 *
 * An iPhone X writes HEIC photos with its HEVC encoder. This phone's is not driven for that and they fail: photos are JPEG.
 * AVFoundation answers the app's questions about the model from a table; one answer becomes "no". Live Photos: camfix.c.
 */
#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#include <stdbool.h>
#include <stdio.h>
#include "hook.h"

static bool (*with_default)(CFStringRef, bool);         /* the same answer by another function */

static bool
answer(CFStringRef q)
{
	if (q != NULL && CFEqual(q, CFSTR("AVGQHEVCEncodingCapability"))) {
		return false;
	}
	return with_default(q, false);
}

__attribute__((constructor)) static void
sweet_camapp(void)
{
	void *l = dlopen("/System/Library/PrivateFrameworks/AVFCapture.framework/AVFCapture", RTLD_NOLOAD | RTLD_LAZY);
	if (l == NULL) {
		l = dlopen("/System/Library/PrivateFrameworks/AVFCapture.framework/AVFCapture", RTLD_LAZY);
	}
	const void *f = l != NULL ? dlsym(l, "AVGestaltGetBoolAnswer") : NULL;
	with_default = l != NULL ? (bool (*)(CFStringRef, bool))dlsym(l, "AVGestaltGetBoolAnswerWithDefault") : NULL;
	const kern_return_t e = f != NULL && with_default != NULL ? hook(f, (const void *)answer) : -1;
	fprintf(stderr, "sweet-camapp: no HEIC: %d\n", e);
}
