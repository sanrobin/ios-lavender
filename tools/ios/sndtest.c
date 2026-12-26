/*
 * sweet-gputest's sound commands. "aud": install SweetAudio.driver from /private/var/sweet-SweetAudio
 * and its .plist, restart mediaserverd. "hal": this process loads the plug-ins itself and plays a
 * melody of 4 s on the default output, without the audio server. "snd": the same through an
 * AudioQueue, as any program plays sound. "mic": the kernel's microphone ring records that melody
 * from the speaker; its notes must be in the recording. Only levels are logged, nothing is kept.
 * "rcv": the melody in a session as for a call (PlayAndRecord: iOS should take the earpiece), then
 * in a playback session (the speaker).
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

/* ---- the microphone, straight from the kernel (mediaserverd must not be recording) ---- */
extern uint32_t mach_task_self_;
extern void *IOServiceMatching(const char *);
extern uint32_t IOServiceGetMatchingService(uint32_t, void *);
extern int IOServiceOpen(uint32_t, uint32_t, uint32_t, uint32_t *);
extern int IOServiceClose(uint32_t);
extern int IOConnectCallStructMethod(uint32_t, uint32_t, const void *, unsigned long, void *, unsigned long *);
extern int IOConnectMapMemory64(uint32_t, uint32_t, uint32_t, uint64_t *, uint64_t *, uint32_t);
extern uint64_t mach_absolute_time(void);

#define SEG 12000u                      /* 0.25 s */
#define SEGS 24u
static int16_t rec[SEG * SEGS];

/* how much of the segment's power is at the note with 2 cos(w) = c, in percent */
static uint32_t
share(const int16_t *p, double c)
{
	double a = 0, b = 0, e = 0;
	for (uint32_t i = 0; i < SEG; i++) {
		double x = p[i], t = x + c * a - b;
		b = a;
		a = t;
		e += x * x;
	}
	double w = (a * a + b * b - c * a * b) * 2 / SEG;
	return e > 0 ? (uint32_t)(100 * w / e) : 0;
}

void
mic_test(struct sg_device *d)
{
	static const double note[3] = { 1.99531050643175, 1.98947754395941, 1.98674553120079 };
	char t[200];
	uint32_t s = IOServiceGetMatchingService(0, IOServiceMatching("SweetAudio")), c = 0;
	uint64_t a = 0, z = 0, st[2] = { 0, 0 };
	unsigned long n = sizeof(st);
	int r = s ? IOServiceOpen(s, mach_task_self_, 1, &c) : -1;
	r = r ? r : IOConnectMapMemory64(c, 0, mach_task_self_, &a, &z, 1);
	int r2 = r ? r : IOConnectCallStructMethod(c, 0, 0, 0, st, &n);
	snprintf(t, sizeof(t), "mtldev: mic: open %#x, start %#x, ring %u bytes", r, r2, (uint32_t)z);
	sg_log(d, t);
	if (r2 || z < 32768) {
		sg_log(d, "mtldev: mic: FAIL");
		return;
	}
	const int16_t *ring = (const int16_t *)a;
	void *at = dlopen("/System/Library/Frameworks/AudioToolbox.framework/AudioToolbox", 2);
	int (*newq)(const Fmt *, void *, void *, void *, void *, uint32_t, void **) = at ? dlsym(at, "AudioQueueNewOutput") : 0;
	int (*alloc)(void *, uint32_t, QBuf **) = at ? dlsym(at, "AudioQueueAllocateBuffer") : 0;
	int (*start)(void *, const void *) = at ? dlsym(at, "AudioQueueStart") : 0;
	int (*dispose)(void *, uint8_t) = at ? dlsym(at, "AudioQueueDispose") : 0;
	enqueue = at ? dlsym(at, "AudioQueueEnqueueBuffer") : 0;
	Fmt f = { 48000, 'lpcm', 4 | 8, 4, 1, 4, 2, 16, 0 };
	void *q = 0;
	r = newq ? newq(&f, fill, 0, 0, 0, 0, &q) : -1;
	for (int i = 0; i < 3 && r == 0; i++) {
		QBuf *b = 0;
		if ((r = alloc(q, 19200, &b)) == 0) {
			fill(0, q, b);
		}
	}
	uint64_t f0 = (mach_absolute_time() - st[0]) * 48000 / st[1];
	r = r ? r : start(q, 0);
	uint32_t got = 0;
	while (got < SEG * SEGS) {
		usleep(50000);
		uint64_t have = (mach_absolute_time() - st[0]) * 48000 / st[1] - 1536;
		for (; got < SEG * SEGS && f0 + got < have; got++) {
			rec[got] = ring[(f0 + got) % 16384];
		}
	}
	if (q) {
		dispose(q, 1);
	}
	IOConnectCallStructMethod(c, 1, 0, 0, 0, 0);
	IOServiceClose(c);
	uint32_t heard[3] = { 0, 0, 0 };
	for (uint32_t g = 0; g < SEGS; g++) {
		const int16_t *p = rec + g * SEG;
		int lo = 0, hi = 0, dc = 0;
		uint64_t e = 0;
		for (uint32_t i = 0; i < SEG; i++) {
			lo = p[i] < lo ? p[i] : lo;
			hi = p[i] > hi ? p[i] : hi;
			dc += p[i];
			e += (uint64_t)((int64_t)p[i] * p[i]);
		}
		uint32_t w[3];
		for (int k = 0; k < 3; k++) {
			w[k] = share(p, note[k]);
			heard[k] += w[k] >= 30;
		}
		snprintf(t, sizeof(t), "mtldev: mic: %u.%02u s: %d to %d, mean %d, power %llu; 523 Hz %u%%, 784 Hz %u%%, 880 Hz %u%%", g / 4,
		    g % 4 * 25, lo, hi, dc / (int)SEG, (unsigned long long)(e / SEG), w[0], w[1], w[2]);
		sg_log(d, t);
	}
	snprintf(t, sizeof(t), "mtldev: mic: play %d; quarter seconds with each note: %u %u %u (up to 4, 8, 4): %s", r, heard[0], heard[1],
	    heard[2], heard[0] >= 2 && heard[1] >= 4 && heard[2] >= 2 ? "PASS" : "FAIL");
	sg_log(d, t);
}

/* ---- "rcv": which output iOS chooses ---- */
extern void *objc_msgSend(void);
extern void *sel_registerName(const char *);
extern void *objc_getClass(const char *);
#define MSG(t, ...) ((t(*)(void *, void *, ##__VA_ARGS__))objc_msgSend)

static void
session(struct sg_device *d, void *av, const char *category)
{
	char t[300], port[80] = "none";
	void *s = MSG(void *)(objc_getClass("AVAudioSession"), sel_registerName("sharedInstance"));
	void **c = dlsym(av, category), *e = 0, *e2 = 0;
	if (!s || !c) {
		sg_log(d, "mtldev: rcv: no AVAudioSession: FAIL");
		return;
	}
	uint8_t a = MSG(uint8_t, void *, void **)(s, sel_registerName("setCategory:error:"), *c, &e);
	uint8_t b = MSG(uint8_t, uint8_t, void **)(s, sel_registerName("setActive:error:"), 1, &e2);
	void *r = MSG(void *)(s, sel_registerName("currentRoute"));
	void *o = r ? MSG(void *)(r, sel_registerName("outputs")) : 0;
	void *p = o ? MSG(void *)(o, sel_registerName("firstObject")) : 0;
	void *n = p ? MSG(void *)(p, sel_registerName("portType")) : 0;
	if (n) {
		CFStringGetCString(n, port, sizeof(port), 0x08000100);
	}
	snprintf(t, sizeof(t), "mtldev: rcv: %s: category %u (error %ld), active %u (error %ld), output: %s", category, a,
	    e ? MSG(long)(e, sel_registerName("code")) : 0, b, e2 ? MSG(long)(e2, sel_registerName("code")) : 0, port);
	sg_log(d, t);
}

void
receiver_test(struct sg_device *d)
{
	void *av = dlopen("/System/Library/Frameworks/AVFAudio.framework/AVFAudio", 2);
	if (!av) {
		sg_log(d, "mtldev: rcv: no AVFAudio: FAIL");
		return;
	}
	session(d, av, "AVAudioSessionCategoryPlayAndRecord");
	sound_test(d);
	pos = calls = 0;
	session(d, av, "AVAudioSessionCategoryPlayback");
	sound_test(d);
}
