/*
 * mtldev: does Metal.framework give this program the SweetMetal device?
 * Calls MTLCreateSystemDefaultDevice() (kernel 0279 with sweetmetal=1, the
 * bundle tools/ios/SweetMetal.c in /System/Library/Extensions) and logs
 * what came back and its -name. Started by launchd as
 * /private/var/sweet-gputest, after the go file like sgtest.
 * It installs the bundle first (the card file tool makes no directories):
 * /private/var/sweet-SweetMetal and /private/var/sweet-SweetMetal.plist,
 * uploaded over USB, are copied into /System/Library/Extensions/SweetMetal.bundle.
 */
#include "sgpu.h"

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
