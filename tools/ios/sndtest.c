/*
 * sweet-gputest's sound commands. "aud": install SweetAudio.driver from /private/var/sweet-SweetAudio
 * and its .plist, restart mediaserverd. "snd": what the audio server knows, then a melody of 4 s
 * through an AudioQueue, as any program plays sound.
 */
#include "sgpu.h"
extern void *dlopen(const char *, int);
extern void *dlsym(void *, const char *);
extern int usleep(unsigned);
extern int snprintf(char *, unsigned long, const char *, ...);

typedef struct { double rate; uint32_t id, flags, bpp, fpp, bpf, ch, bits, r; } Fmt;
typedef struct QBuf { uint32_t cap; void *data; uint32_t used; void *user; uint32_t pc; void *pd; uint32_t pn; } QBuf;
typedef struct { uint32_t sel, scope, elem; } PA;

static double s1, s2, coef;
static uint32_t pos, calls;
static int (*enqueue)(void *, QBuf *, uint32_t, const void *);

/* two samples a period apart give the sine: x[n] = 2 cos(w) x[n-1] - x[n-2] */
static void
fill(void *user, void *q, QBuf *b)
{
	static const double c2[8] = { 1.99531050643175, 1.99531050643175, 1.98947754395941, 1.98947754395941, 1.98674553120079, 1.98674553120079, 1.98947754395941, 1.98947754395941 };
	static const double s[8] = { 0.0684397, 0.0684397, 0.1024440, 0.1024440, 0.1149372, 0.1149372, 0.1024440, 0.1024440 };
	int16_t *p = b->data;
	uint32_t n = b->cap / 4;
	calls++;
	for (uint32_t i = 0; i < n; i++, pos++) {
		uint32_t k = pos / 24000, r = pos % 24000;
		double v = 0;
		if (k < 8) {
			if (r == 0) {
				coef = c2[k];
				s1 = s[k];
				s2 = 0;
			} else {
				double t = coef * s1 - s2;
				s2 = s1;
				s1 = t;
			}
			v = s2 * 9000.0 * (24000 - r) / 24000;
		}
		p[2 * i] = p[2 * i + 1] = (int16_t)v;
	}
	b->used = n * 4;
	if (enqueue) {
		enqueue(q, b, 0, 0);
	}
}

void
sound_test(struct sg_device *d)
{
	char t[160];
	void *ca = dlopen("/System/Library/Frameworks/CoreAudio.framework/CoreAudio", 2);
	void *at = dlopen("/System/Library/Frameworks/AudioToolbox.framework/AudioToolbox", 2);
	int (*get)(uint32_t, const PA *, uint32_t, const void *, uint32_t *, void *) = ca ? dlsym(ca, "AudioObjectGetPropertyData") : 0;
	snprintf(t, sizeof(t), "mtldev: sound: CoreAudio %d AudioToolbox %d get %d", ca != 0, at != 0, get != 0);
	sg_log(d, t);
	if (get) {
		uint32_t ids[16], n = sizeof(ids), def = 0;
		PA a = { 'dev#', 'glob', 0 };
		int r = get(1, &a, 0, 0, &n, ids);
		uint32_t dn = 4;
		a.sel = 'dOut';
		int r2 = get(1, &a, 0, 0, &dn, &def);
		snprintf(t, sizeof(t), "mtldev: sound: devices: %d, %u; default output: %d, %u", r, r ? 0 : n / 4, r2, def);
		sg_log(d, t);
	}
	if (!at) {
		return;
	}
	int (*newq)(const Fmt *, void *, void *, void *, void *, uint32_t, void **) = dlsym(at, "AudioQueueNewOutput");
	int (*alloc)(void *, uint32_t, QBuf **) = dlsym(at, "AudioQueueAllocateBuffer");
	int (*start)(void *, const void *) = dlsym(at, "AudioQueueStart");
	int (*dispose)(void *, uint8_t) = dlsym(at, "AudioQueueDispose");
	int (*enq)(void *, QBuf *, uint32_t, const void *) = dlsym(at, "AudioQueueEnqueueBuffer");
	Fmt f = { 48000, 'lpcm', 4 | 8, 4, 1, 4, 2, 16, 0 };
	void *q = 0;
	int r = newq(&f, fill, 0, 0, 0, 0, &q);
	snprintf(t, sizeof(t), "mtldev: sound: AudioQueueNewOutput: %d", r);
	sg_log(d, t);
	if (r) {
		return;
	}
	enqueue = enq;
	for (int i = 0; i < 3; i++) {
		QBuf *b = 0;
		if ((r = alloc(q, 19200, &b)) == 0) {
			fill(0, q, b);
		}
	}
	int r2 = start(q, 0);
	snprintf(t, sizeof(t), "mtldev: sound: buffers %d, AudioQueueStart: %d", r, r2);
	sg_log(d, t);
	usleep(5500000);
	snprintf(t, sizeof(t), "mtldev: sound: %u buffers filled in 5.5 s (56 or so expected): %s", calls, calls > 45 ? "PASS" : "FAIL");
	sg_log(d, t);
	dispose(q, 1);
}
