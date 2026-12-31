/*
 * ASTC pictures without the "pre-twiddled" order, for a program that has no Metal device.
 *
 * iOS keeps wallpapers, their blurred copies (behind the call screen) and pictures of apps as ASTC files, the blocks already in the
 * GPU's own order. ImageIO asks the Metal device for that order; without a device it writes the blocks row by row, says "pre-twiddled"
 * all the same, and reads such a file back as noise, which is magenta. So the option is taken out where pictures are added: the file
 * then says what it is.
 */
#include <dlfcn.h>
#include <libkern/OSCacheControl.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include "hook.h"

/* a page of its own: the replaced function's first instructions, then a jump to the rest of it */
extern uint32_t sweet_kept[];
__asm__(".section __TEXT,__kept,regular,pure_instructions\n.p2align 14\n_sweet_kept:\n.space 16384\n.text\n");

static CFStringRef twiddle_key;

static void
add_linear(void *to, CGImageRef image, CFDictionaryRef how)
{
	CFMutableDictionaryRef linear = NULL;
	if (how != NULL && twiddle_key != NULL && CFDictionaryGetValue(how, twiddle_key) == kCFBooleanTrue) {
		linear = CFDictionaryCreateMutableCopy(NULL, 0, how);
		if (linear != NULL) {
			CFDictionarySetValue(linear, twiddle_key, kCFBooleanFalse);
		}
	}
	((void (*)(void *, CGImageRef, CFDictionaryRef))(void *)sweet_kept)(to, image, linear != NULL ? linear : how);
	if (linear != NULL) {
		CFRelease(linear);
	}
}

/* 0, or why not */
static int
linear_pictures(void)
{
	void *io = dlopen("/System/Library/Frameworks/ImageIO.framework/ImageIO", RTLD_LAZY);
	const uint32_t *add = io ? dlsym(io, "CGImageDestinationAddImage") : NULL;
	const CFStringRef *key = io ? dlsym(io, "kCGImagePropertyASTCPreTwiddle") : NULL;
	if (add == NULL || key == NULL) {
		return -1;
	}
	for (int i = 0; i < 4; i++) {
		/* only "sub sp, sp, #n" and "stp" may move: they mean the same anywhere */
		if ((add[i] & 0xff8003ff) != 0xd10003ff && (add[i] & 0xfe400000) != 0xa8000000 && (add[i] & 0xfe400000) != 0x6c000000) {
			return -2;
		}
	}
	const struct { uint32_t first[4], ldr, br; const uint32_t *rest; } __attribute__((packed)) kept = {
		{ add[0], add[1], add[2], add[3] }, 0x58000050, 0xd61f0200, add + 4 };
	const vm_address_t page = (vm_address_t)sweet_kept;
	if (vm_protect(mach_task_self(), page, 16384, 0, VM_PROT_READ | VM_PROT_WRITE | VM_PROT_COPY) != 0) {
		return -3;
	}
	memcpy((void *)page, &kept, sizeof(kept));
	if (vm_protect(mach_task_self(), page, 16384, 0, VM_PROT_READ | VM_PROT_EXECUTE) != 0) {
		return -4;
	}
	sys_icache_invalidate((void *)page, sizeof(kept));
	twiddle_key = *key;
	return hook(add, (const void *)add_linear);
}
