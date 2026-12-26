/*
 * sweet-gputest's "pho" command: puts the pictures /private/var/sweet-photo-1.jpg to -9.jpg into the
 * phone's Photos library through PhotoKit, as an app would, and removes the files it added.
 * tools/sweet-photo.py uploads the pictures and starts it.
 */
#include "sgpu.h"
extern void *dlopen(const char *, int);
extern char *dlerror(void);
extern int access(const char *, int);
extern int unlink(const char *);
extern int seteuid(unsigned);
extern int snprintf(char *, unsigned long, const char *, ...);
extern uint8_t CFStringGetCString(const void *, char *, long, uint32_t);
extern const void *CFStringCreateWithCString(const void *, const char *, uint32_t);
typedef struct objc_object *id;
typedef struct objc_selector *SEL;
extern id objc_getClass(const char *);
extern SEL sel_registerName(const char *);
extern void objc_msgSend(void);
#define UTF8 0x08000100
#define S_(n) sel_registerName(n)
#define SEND0(r, o, n) ((r (*)(id, SEL))objc_msgSend)((o), S_(n))
#define SEND1(r, o, n, T, a) ((r (*)(id, SEL, T))objc_msgSend)((o), S_(n), (a))

static id url, made;                    /* static: the block captures nothing */

static unsigned long
pictures(void)
{
	id r = ((id (*)(id, SEL, long, id))objc_msgSend)(objc_getClass("PHAsset"), S_("fetchAssetsWithMediaType:options:"), 1, 0);
	return r ? SEND0(unsigned long, r, "count") : 0;
}

void
photo_add(struct sg_device *d)
{
	char t[200], p[64], why[120];
	void *h = dlopen("/System/Library/Frameworks/Photos.framework/Photos", 2);
	if (!h) {
		snprintf(t, sizeof(t), "photo: Photos.framework: %.120s", dlerror());
		sg_log(d, t);
		return;
	}
	int e = seteuid(501);                   /* the library belongs to mobile */
	id lib = SEND0(id, objc_getClass("PHPhotoLibrary"), "sharedPhotoLibrary");
	long may = SEND1(long, objc_getClass("PHPhotoLibrary"), "authorizationStatusForAccessLevel:", long, 2);
	snprintf(t, sizeof(t), "photo: library %p, as mobile %d, allowed %ld (3: yes), %lu pictures", (void *)lib, e, may, pictures());
	sg_log(d, t);
	for (int i = 1; i <= 9 && lib; i++) {
		snprintf(p, sizeof(p), "/private/var/sweet-photo-%d.jpg", i);
		if (access(p, 4)) {
			continue;
		}
		url = SEND1(id, objc_getClass("NSURL"), "fileURLWithPath:", id, (id)CFStringCreateWithCString(0, p, UTF8));
		id err = 0;
		made = 0;
		int ok = ((signed char (*)(id, SEL, void (^)(void), id *))objc_msgSend)(lib, S_("performChangesAndWait:error:"), ^{
			made = SEND1(id, objc_getClass("PHAssetChangeRequest"), "creationRequestForAssetFromImageAtFileURL:", id, url);
		}, &err);
		why[0] = 0;
		if (err) {
			(void)CFStringGetCString(SEND0(const void *, err, "description"), why, sizeof(why), UTF8);
		}
		snprintf(t, sizeof(t), "photo: picture %d: %s (request %p) %s", i, ok ? "ADDED" : "FAILED", (void *)made, why);
		sg_log(d, t);
		if (ok) {
			(void)seteuid(0);
			unlink(p);
			(void)seteuid(501);
		}
	}
	snprintf(t, sizeof(t), "photo: now %lu pictures", pictures());
	sg_log(d, t);
	(void)seteuid(0);
}
