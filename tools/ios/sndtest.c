/*
 * sweet-gputest's sound commands. "aud": install SweetAudio.driver from /private/var/sweet-SweetAudio
 * and its .plist, restart mediaserverd. "hal": this process loads the plug-ins itself and plays a
 * melody of 4 s on the default output, without the audio server. "snd": the same through an
 * AudioQueue, as any program plays sound.
 */
#include "sgpu.h"
extern void *dlopen(const char *, int);
extern void *dlsym(void *, const char *);
extern int usleep(unsigned);
extern uint8_t CFStringGetCString(const void *, char *, long, uint32_t);
extern int snprintf(char *, unsigned long, const char *, ...);

typedef struct { double rate; uint32_t id, flags, bpp, fpp, bpf, ch, bits, r; } Fmt;
typedef struct QBuf { uint32_t cap; void *data; uint32_t used; void *user; uint32_t pc; void *pd; uint32_t pn; } QBuf;
typedef struct { uint32_t sel, scope, elem; } PA;

static double s1, s2, coef;
static uint32_t pos, calls;
static int (*enqueue)(void *, QBuf *, uint32_t, const void *);

/* two samples a period apart give the sine: x[n] = 2 cos(w) x[n-1] - x[n-2] */
static double
next_sample(void)
{
	static const double c2[8] = { 1.99531050643175, 1.99531050643175, 1.98947754395941, 1.98947754395941, 1.98674553120079,
		                      1.98674553120079, 1.98947754395941, 1.98947754395941 };
	static const double s[8] = { 0.0684397, 0.0684397, 0.1024440, 0.1024440, 0.1149372, 0.1149372, 0.1024440, 0.1024440 };
	uint32_t k = pos / 24000, r = pos % 24000;
	pos++;
	if (k >= 8) {
		return 0;
	}
	if (r == 0) {
		coef = c2[k];
		s1 = s[k];
		s2 = 0;
	} else {
		double t = coef * s1 - s2;
		s2 = s1;
		s1 = t;
	}
	return s2 * 0.27 * (24000 - r) / 24000;
}

static void
fill(void *user, void *q, QBuf *b)
{
	int16_t *p = b->data;
	uint32_t n = b->cap / 4;
	calls++;
	for (uint32_t i = 0; i < n; i++) {
		p[2 * i] = p[2 * i + 1] = (int16_t)(next_sample() * 32767);
	}
	b->used = n * 4;
	if (enqueue) {
		enqueue(q, b, 0, 0);
	}
}

typedef struct { uint32_t n, pad; struct { uint32_t ch, bytes; float *data; } b[1]; } BufList;
static int
io_proc(uint32_t dev, const void *now, const BufList *in, const void *int_, BufList *out, const void *outt, void *user)
{
	calls++;
	if (out && out->n && out->b[0].ch == 2) {
		for (uint32_t i = 0; i < out->b[0].bytes / 8; i++) {
			out->b[0].data[2 * i] = out->b[0].data[2 * i + 1] = (float)next_sample();
		}
	}
	return 0;
}

void
hal_test(struct sg_device *d)
{
	char t[160];
	void *ca = dlopen("/System/Library/Frameworks/CoreAudio.framework/CoreAudio", 2);
	int (*get)(uint32_t, const PA *, uint32_t, const void *, uint32_t *, void *) = ca ? dlsym(ca, "AudioObjectGetPropertyData") : 0;
	int (*mk)(uint32_t, void *, void *, void **) = ca ? dlsym(ca, "AudioDeviceCreateIOProcID") : 0;
	int (*go)(uint32_t, void *) = ca ? dlsym(ca, "AudioDeviceStart") : 0, (*end)(uint32_t, void *) = ca ? dlsym(ca, "AudioDeviceStop") : 0;
	if (!get || !mk || !go || !end) {
		sg_log(d, "mtldev: hal: a function is missing: FAIL");
		return;
	}
	PA a = { 'dOut', 'glob', 0 };
	uint32_t dev = 0, n = 4;
	int r = get(1, &a, 0, 0, &n, &dev);
	/* every object the audio layer has made so far, by its number */
	for (uint32_t o = 2; o < 200; o++) {
		uint32_t cls = 0, tr = 0, m = 4;
		void *uid = 0;
		char u[64] = "-";
		PA c = { 'clas', 'glob', 0 };
		if (get(o, &c, 0, 0, &m, &cls) || (cls != 'adev' && cls != 'aagg' && cls != 'vdev' && cls != 'aplg' && cls != 'edev')) {
			continue;
		}
		c.sel = 'tran';
		m = 4;
		(void)get(o, &c, 0, 0, &m, &tr);
		c.sel = cls == 'aplg' ? 'piid' : 'uid ';
		m = 8;
		if (get(o, &c, 0, 0, &m, &uid) == 0 && uid) {
			CFStringGetCString(uid, u, sizeof(u), 0x08000100);
		}
		snprintf(t, sizeof(t), "mtldev: hal: object %u class %08x transport %08x: %s", o, cls, tr, u);
		sg_log(d, t);
	}
	void *id = 0;
	int r2 = mk(dev, io_proc, 0, &id), r3 = go(dev, id);
	snprintf(t, sizeof(t), "mtldev: hal: default output %u (%d), proc %d, start %d", dev, r, r2, r3);
	sg_log(d, t);
	usleep(4500000);
	int r4 = end(dev, id);
	snprintf(t, sizeof(t), "mtldev: hal: stop %d, %u calls, %u frames in 4.5 s (216000 or so expected): %s", r4, calls, pos,
	    pos > 200000 && pos < 235000 ? "PASS" : "FAIL");
	sg_log(d, t);
}

void
sound_test(struct sg_device *d)
{
	char t[160];
	void *at = dlopen("/System/Library/Frameworks/AudioToolbox.framework/AudioToolbox", 2);
	sg_log(d, "mtldev: sound: through an AudioQueue");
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
