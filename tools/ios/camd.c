/*
 * sweet-camd: runs the camera (kernel 0390, AppleH10CamIn client 'swcm'). iOS's camera service talks to a driver of Apple's camera
 * processor; the kernel hands on what it asks. This program sets up sensor, receiver, decoder, router and picture front end (the
 * order found with tools/sweet-cam.py), turns each raw picture into the format of iOS's buffers and hands them back.
 * Wiring, register tables and answers: /private/var/sweet-camera.conf (tools/mkcamera.py). Log: /private/var/sweet-camd.log.
 */
#include <mach/mach_time.h>
#include <dispatch/dispatch.h>
#include <fcntl.h>
#include <pthread.h>
#include <pthread/qos.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <IOSurface/IOSurfaceRef.h>
#include "scale.h"

/* launchd ends unknown programs at 6 MB, whatever their job says. Command 7, SET_MEMLIMIT_PROPERTIES {active, flags, inactive, flags} */
extern int memorystatus_control(uint32_t command, int32_t pid, uint32_t flags, void *buffer, size_t size);

static io_connect_t cam;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed = PTHREAD_COND_INITIALIZER;
static bool show = true;

/* the card is slow: lines wait in memory for a thread of their own */
static char pending[1 << 18];
static size_t npending;
static pthread_mutex_t log_lock = PTHREAD_MUTEX_INITIALIZER;

static void
say(const char *f, ...)
{
	static uint32_t lines;
	char t[1024];
	va_list a;
	int n = snprintf(t, sizeof(t), "%9.3f ", clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1e9);
	va_start(a, f);
	n += vsnprintf(t + n, sizeof(t) - (size_t)n - 1, f, a);
	va_end(a);
	n = n > (int)sizeof(t) - 2 ? (int)sizeof(t) - 2 : n;
	t[n++] = '\n';
	pthread_mutex_lock(&log_lock);
	if (lines++ < 6000 && npending + (size_t)n <= sizeof(pending)) {
		memcpy(pending + npending, t, (size_t)n);
		npending += (size_t)n;
	}
	pthread_mutex_unlock(&log_lock);
}

static void *
writer(void *arg)
{
	static char t[sizeof(pending)];
	(void)arg;
	pthread_set_qos_class_self_np(QOS_CLASS_UTILITY, 0);
	for (;;) {
		pthread_mutex_lock(&log_lock);
		const size_t n = npending;
		memcpy(t, pending, n);
		npending = 0;
		pthread_mutex_unlock(&log_lock);
		if (n != 0) {
			(void)write(STDOUT_FILENO, t, n);
		}
		usleep(300000);
	}
	return NULL;
}

/* ---- settings ---- */

struct reg { uint32_t reg, val, ms; };
struct mode { uint32_t w, h, line, frame, kbit, speed; struct reg *r; uint32_t n; };
#define CHANNELS 6
static struct sensor {
	uint32_t port, lanes, bus, addr, wide, clkcmd, clkbr, clkpin, reset, high[2], vdig;
	uint32_t lines, gain, one, most, spare;
	char order[8];
	struct reg init[1024];
	uint32_t ninit, nmodes;
	struct mode mode[8];
	uint32_t lensbus, lens, low, high_, nlens;      /* the focus motor: its positions are 10 bits in registers 3 and 4 */
	struct reg lensinit[16];
	struct { double r, b; } white[8];               /* red/green and blue/green of white paper, from blue to yellow light */
	struct { double r, m[9]; } matrix[4];           /* sensor's colours -> sRGB in the light with that red/green */
	uint32_t nwhite, nmatrix;
	uint32_t framereg;                              /* a picture's length in lines: more for longer exposures */
	uint32_t mains;                                 /* Hz: lamps pulse twice as often; exposures last whole pulses */
	uint32_t turned;                                /* 180: the sensor is mounted the other way round */
	uint32_t full;                                  /* up to this gain a photo is taken with all points */
} sensors[CHANNELS], *now = &sensors[0];                /* by iOS's channel: 0 back, 2 front; the one in use */
#define conf (*now)

static bool
answer(uint32_t op, uint32_t off, const char *hex)
{
	struct { uint32_t op, off; uint8_t d[256]; } a = { op, off, { 0 } };
	size_t n = 0;
	for (unsigned v; n < sizeof(a.d) && sscanf(hex + 2 * n, "%2x", &v) == 1; n++) {
		a.d[n] = (uint8_t)v;
	}
	return IOConnectCallStructMethod(cam, 5, &a, 8 + n, NULL, NULL) == 0;
}

static bool
settings(void)
{
	FILE *f = fopen("/private/var/sweet-camera.conf", "r");
	char l[700], hex[520];
	struct reg r;
	struct mode *m = NULL;
	uint32_t op, off;
	for (uint32_t i = 0; f != NULL && i < CHANNELS; i++) {
		for (uint32_t k = 0; k < sensors[i].nmodes; k++) {
			free(sensors[i].mode[k].r);
		}
	}
	if (f != NULL) {
		memset(sensors, 0, sizeof(sensors));
	}
	while (f != NULL && fgets(l, sizeof(l), f) != NULL) {
		if (sscanf(l, "channel %u", &op) == 1) {
			now = &sensors[op < CHANNELS ? op : 0];
			m = NULL;
			continue;
		}
		if (sscanf(l, "sensor %u %u %x %x %u", &conf.port, &conf.lanes, &conf.bus, &conf.addr, &conf.wide) == 5 ||
		    sscanf(l, "clock %x %x %u", &conf.clkcmd, &conf.clkbr, &conf.clkpin) == 3 ||
		    sscanf(l, "pins %u %u %u %x", &conf.reset, &conf.high[0], &conf.high[1], &conf.vdig) == 4 ||
		    sscanf(l, "expose %x %x %x %x %u %7s", &conf.lines, &conf.gain, &conf.one, &conf.most, &conf.spare, conf.order) == 6) {
			continue;
		}
		if (sscanf(l, "full %u", &conf.full) == 1 || sscanf(l, "frame %x", &conf.framereg) == 1 ||
		    sscanf(l, "mains %u", &conf.mains) == 1 || sscanf(l, "turned %u", &conf.turned) == 1) {
			continue;
		}
		double d[10];
		if (sscanf(l, "lens %x %x %u %u", &conf.lensbus, &conf.lens, &conf.low, &conf.high_) == 4) {
			continue;
		}
		if (sscanf(l, "l %x %x %u", &r.reg, &r.val, &r.ms) == 3 && conf.nlens < 16) {
			conf.lensinit[conf.nlens++] = r;
			continue;
		}
		if (sscanf(l, "white %lf %lf", d, d + 1) == 2 && conf.nwhite < 8) {
			conf.white[conf.nwhite].r = d[0];
			conf.white[conf.nwhite++].b = d[1];
			continue;
		}
		if (sscanf(l, "matrix %lf %lf %lf %lf %lf %lf %lf %lf %lf %lf", d, d + 1, d + 2, d + 3, d + 4, d + 5, d + 6, d + 7, d + 8, d + 9) == 10 &&
		    conf.nmatrix < 4) {
			conf.matrix[conf.nmatrix].r = d[0];
			memcpy(conf.matrix[conf.nmatrix++].m, d + 1, 9 * sizeof(d[0]));
			continue;
		}
		if (sscanf(l, "answer %x %x %511s", &op, &off, hex) == 3) {
			if (!answer(op, off, hex)) {
				say("answer %x: refused", op);
			}
		} else if (sscanf(l, "i %x %x %u", &r.reg, &r.val, &r.ms) == 3 && conf.ninit < 1024) {
			conf.init[conf.ninit++] = r;
		} else if (strncmp(l, "mode ", 5) == 0 && conf.nmodes < 8) {
			m = &conf.mode[conf.nmodes++];
			m->r = calloc(1024, sizeof(r));
			(void)sscanf(l, "mode %u %u %u %u %u %u", &m->w, &m->h, &m->line, &m->frame, &m->kbit, &m->speed);
		} else if (m != NULL && m->n < 1024 && sscanf(l, "r %x %x %u", &r.reg, &r.val, &r.ms) == 3) {
			m->r[m->n++] = r;
		}
	}
	if (f != NULL) {
		fclose(f);
	}
	bool any = false;
	for (uint32_t i = 0; i < CHANNELS; i++) {
		now = &sensors[i];
		if (conf.nmodes != 0) {
			any = true;
			say("settings of channel %u: %u modes, %u start-up registers, lens %x, %u whites, %u matrices", i, conf.nmodes, conf.ninit, conf.lens,
			    conf.nwhite, conf.nmatrix);
		}
	}
	now = &sensors[0];
	return any;
}

/* is the file another one than at the last call? */
static bool
new_settings(void)
{
	static struct timespec at;
	struct stat st;
	if (stat("/private/var/sweet-camera.conf", &st) != 0 || (st.st_mtimespec.tv_sec == at.tv_sec && st.st_mtimespec.tv_nsec == at.tv_nsec)) {
		return false;
	}
	at = st.st_mtimespec;
	return true;
}

/* ---- the hardware ---- */

enum { MMCC = 0xc8c0000, TLMM = 0x3100000, TLMM_N = 0x3900000, FRONT = 0xca10000, ROUTER = 0xca31000, SMMU = 0xcd00000, REGULATOR = 0x616f646c };
static char reply[2048];

static const char *
command(const char *f, ...)
{
	char t[2048];
	va_list a;
	va_start(a, f);
	vsnprintf(t, sizeof(t), f, a);
	va_end(a);
	size_t n = sizeof(reply);
	reply[0] = 0;
	if (IOConnectCallStructMethod(cam, 0, t, strlen(t) + 1, reply, &n) != 0) {
		strlcpy(reply, "the kernel refuses", sizeof(reply));
	}
	return reply;
}

static uint32_t
rd(uint32_t pa)
{
	return (uint32_t)strtoul(command("r %x", pa), NULL, 16);
}

/* how: 'w' write, 's' set bits, 'c' clear bits; pairs of address and value */
static void
put(char how, unsigned n, const uint32_t *p)
{
	for (unsigned i = 0; i < n; i += 100) {
		char t[2048];
		int at = snprintf(t, sizeof(t), "%c", how);
		for (unsigned k = i; k < n && k < i + 100; k += 2) {
			at += snprintf(t + at, sizeof(t) - (size_t)at, " %x %x", p[k], p[k + 1]);
		}
		if (strncmp(command("%s", t), "ok", 2) != 0) {
			say("%.40s...: %s", t, reply);
		}
	}
}
#define WR(...)  put('w', sizeof((uint32_t[]){ __VA_ARGS__ }) / 4, (uint32_t[]){ __VA_ARGS__ })
#define SET(...) put('s', sizeof((uint32_t[]){ __VA_ARGS__ }) / 4, (uint32_t[]){ __VA_ARGS__ })
#define CLR(...) put('c', sizeof((uint32_t[]){ __VA_ARGS__ }) / 4, (uint32_t[]){ __VA_ARGS__ })

static bool
until(uint32_t pa, uint32_t mask, uint32_t want, const char *what)
{
	uint32_t v = 0;
	for (int i = 0; i < 200; i++) {
		if (((v = rd(pa)) & mask) == want) {
			return true;
		}
	}
	say("%s: %08x", what, v);
	return false;
}

static void
branch(uint32_t off, bool on)
{
	put(on ? 's' : 'c', 2, (uint32_t[]){ MMCC + off, 1 });
	if (on) {
		(void)until(MMCC + off, 1u << 31, 0, "clock");
	}
}

static void
gdsc(uint32_t off)
{
	CLR(MMCC + off, 1);
	(void)until(MMCC + off, 1u << 31, 1u << 31, "power switch");
}

static void
rate(uint32_t off, uint32_t src, uint32_t div2, uint32_t m, uint32_t n)
{
	WR(MMCC + off + 8, m, MMCC + off + 12, ~(n - m) & 0xff, MMCC + off + 16, ~n & 0xff,
	    MMCC + off + 4, src << 8 | (div2 > 1 ? div2 - 1 : 0) | (m ? 2 << 12 : 0));
	SET(MMCC + off, 1);
	(void)until(MMCC + off, 1, 0, "root clock");
}

static void
pin(uint32_t g, uint32_t func, int out, uint32_t pull, uint32_t drive)
{
	const uint32_t base = (g == 62 ? TLMM_N : TLMM) + 0x1000 * g;
	if (out >= 0) {
		WR(base + 4, out ? 2 : 0);
	}
	WR(base, pull | func << 2 | drive << 6 | (out >= 0 ? 0x200 : 0));
}

static bool
i2c(const struct reg *r, uint32_t n)
{
	for (uint32_t i = 0; i < n;) {
		char t[2048];
		int at = snprintf(t, sizeof(t), "iw %x %x 2 %x", conf.bus, conf.addr, conf.wide);
		uint32_t ms = 0;
		for (uint32_t k = 0; i < n && k < 60 && ms == 0; k++, i++) {
			at += snprintf(t + at, sizeof(t) - (size_t)at, " %x %x", r[i].reg, r[i].val);
			ms = r[i].ms;
		}
		if (strncmp(command("%s", t), "ok", 2) != 0) {
			say("sensor: %s", reply);
			return false;
		}
		usleep(1000 * ms);
	}
	return true;
}

static void
sensor_power(bool on)
{
	pin(conf.reset, 0, 0, 0, 0);
	if (!on) {
		branch(conf.clkbr, false);
		pin(conf.clkpin, 0, -1, 1, 0);
		command("p %x 44 0", conf.vdig);
		pin(conf.high[0], 0, 0, 0, 0);
		pin(conf.high[1], 0, 0, 0, 0);
		return;
	}
	command("v 69786d6d 0 7a484b %x", 406000);
	branch(0x5024, true);
	gdsc(0x34a0);
	branch(0x3484, true);
	branch(0x348c, true);
	rate(0x3300, 6, 16, 0, 0);
	branch(0x3348, true);
	branch(0x3344, true);
	for (uint32_t g = 36; g < 40; g++) {
		pin(g, 1, -1, 3, 0);
	}
	say("I2C controller: %s", command("i"));
	pin(conf.high[0], 0, 1, 0, 0);
	pin(conf.high[1], 0, 1, 0, 0);
	static const uint8_t p[][2] = { { 0x40, 1 }, { 0x41, 0 }, { 0x42, 5 }, { 0x44, 0x80 }, { 0x45, 1 }, { 0x46, 0x80 } };
	for (unsigned i = 0; i < 6; i++) {
		command("p %x %x %x", conf.vdig, p[i][0], p[i][1]);
	}
	command("v %x b 7675 %x", REGULATOR, 1800000);
	command("v %x b 6e657773 1", REGULATOR);
	usleep(5000);
	pin(conf.clkpin, 1, -1, 0, 1);
	if ((rd(MMCC + 0x190) & 0x80000001) != 0x80000001) {            /* the PLL for its clock */
		SET(MMCC + 0x190, 2);
		SET(MMCC + 0x190, 4);
		(void)until(MMCC + 0x190, 1u << 31, 1u << 31, "PLL");
		SET(MMCC + 0x190, 1);
	}
	rate(conf.clkcmd, 3, 2, 1, 24);
	branch(conf.clkbr, true);
	usleep(5000);
	pin(conf.reset, 0, 1, 0, 0);
	usleep(20000);
}

/* the PLL is the video encoder's too (vided.c): whoever leaves last takes the vote back */
static void
pll(bool on)
{
	static int f = -1;
	if (f < 0) {
		f = open("/private/var/sweet-mmpll0.lock", O_RDWR | O_CREAT, 0644);
	}
	if (on) {
		(void)flock(f, LOCK_SH);
		SET(MMCC + 0x1f0, 1);
	} else {
		if (flock(f, LOCK_EX | LOCK_NB) == 0) {
			CLR(MMCC + 0x1f0, 1);
		}
		(void)flock(f, LOCK_UN);
	}
}

static const uint32_t decoder_clocks[3][3] = { { 0x30bc, 0x30b4, 0x30d4 }, { 0x3128, 0x3124, 0x3144 }, { 0x3188, 0x3184, 0x31a4 } };

static void
receive(void)
{
	static const uint32_t dec[3] = { 0x3090, 0x3100, 0x3160 }, tim[3] = { 0x3000, 0x3030, 0x3060 };
	const uint32_t p = conf.port, *d = decoder_clocks[p];
	pll(true);
	(void)until(MMCC + 0xc000, 1u << 31, 1u << 31, "MMPLL0");
	branch(0xe004, true);
	branch(0xe008, true);
	branch(0x3224, true);
	gdsc(0x3664);
	rate(dec[p], 1, 4, 0, 0);
	rate(tim[p], 5, 6, 0, 0);
	rate(0x3800, 1, 6, 0, 0);
	rate(0x3600, 1, 4, 0, 0);
	const uint32_t b[] = { d[0], d[1], d[1] + 0x30, d[2], 0x3024 + 0x30 * p, 0x3740 + 4 * p, 0x3730 + 4 * p, 0x374c,
		0x36a8, 0x3704, 0x36b8, 0x3668, 0x36bc, 0x3720, 0x3c3c };
	for (unsigned i = 0; i < sizeof(b) / 4; i++) {
		branch(b[i], true);
	}
}

static void
receiver_off(void)
{
	const uint32_t p = conf.port, *d = decoder_clocks[p], v = FRONT;
	WR(ROUTER + 0x248, 0);
	usleep(100000);
	WR(ROUTER + 0x248, 2 << 8);
	WR(v + 0xcec, 1, v + 0x4ac, 2);
	usleep(20000);
	WR(v + 0x60, 1 << 8, v + 0x68, 0xffffffff, v + 0x58, 1, v + 0x400, 1);
	(void)until(v + 0x70, 1 << 8, 1 << 8, "front end bus halt");
	WR(v + 0x400, 0, v + 0x84, 0, v + 0x5c, 0, v + 0x60, 0, v + 0x18, 0x3ff);
	WR(0xca30010 + 0x400 * p, 0x7fff, ROUTER + 8, 0x000f1fff, 0xc824000 + 0x1000 * p + 0x818, 0);
	usleep(5000);
	const uint32_t b[] = { 0x3c3c, 0x3720, 0x36bc, 0x3668, 0x36b8, 0x3704, 0x36a8, 0x374c, 0x3730 + 4 * p, 0x3740 + 4 * p,
		0x3024 + 0x30 * p, d[2], d[1] + 0x30, d[1], d[0] };
	for (unsigned i = 0; i < sizeof(b) / 4; i++) {
		branch(b[i], false);
	}
	pll(false);
}

/* how long the receiver waits at the start of a line, by the link's speed */
static uint32_t
settle(const struct mode *m)
{
	return (uint32_t)((85000 + 6000000000ull / m->kbit) / 5000 - 6);
}

static void
receiver_on(const struct mode *m, uint32_t ping, uint32_t pong)
{
	const uint32_t p = conf.port, n = conf.lanes, b = 0xc824000 + 0x1000 * p, d = 0xca30000 + 0x400 * p, i = ROUTER, v = FRONT;
	/* receiver */
	WR(0xca00120 + 4 * p, p);
	WR(b + 0x800, 1);
	usleep(6000);
	WR(b + 0x800, 0, b + 0x814, 0x80 | (n == 4 ? 0x55 : 5), b + 0x818, 1, b + 0x81c, 2, b + 0x800, 0);
	for (uint32_t k = 0; k <= n; k++) {
		const uint32_t o = b + 0x100 * (k < n ? 2 * k : 7);
		WR(o, 0xd7, o + 4, 8, o + 8, settle(m), o + 0x10, 0x52, o + 0x2c, 1, o + 0x30, 2, o + 0x34, 3, o + 0x38, 1, o + 0x1c, 0xa,
		    o + 0x3c, 0xb8);
	}
	WR(b + 0x700, 0xc0, b + 0x70c, 0xa5, b + 0x728, 4);
	for (uint32_t k = 11; k < 22; k++) {
		WR(b + 0x800 + 4 * k, 0);
	}
	/* the front ends' streams go through the SMMU untranslated */
	WR(SMMU + 0x1010, 0x10003, SMMU + 0x24000, 0);
	for (uint32_t k = 0; k < 4; k++) {
		WR(SMMU + 0xc04 + 4 * k, 4, SMMU + 0x804 + 4 * k, 1u << 31 | (0xc00 + k));
	}
	/* decoder: 10 bits, passed on as they come; router */
	WR(d + 0x10, 0x7fff);
	usleep(2000);
	WR(d + 4, (n - 1) | 0x3210 << 4, d + 8, p << 17 | 9);
	WR(d + 0x14, 0x2b, d + 0x24, 3 | 2 << 4, d + 0x64, 0x7fffffff, d + 0x68, 0x7fffffff);
	WR(0xca00028, (rd(0xca00028) & ~0xfu) | p);
	WR(i + 8, 0x000f1fff);
	usleep(2000);
	WR(i + 0x244, (rd(i + 0x244) & ~0x30u) | p << 4, i + 0x264, 1, i + 0x208, 0x02492000, i + 0x230, 0x02492000, i + 0x1c, 1);
	/* front end 0 */
	WR(v + 0x5c, 1u << 31, v + 0x18, 0x3ff);
	usleep(2000);
	WR(v + 0x64, 0xffffffff, v + 0x68, 0xffffffff, v + 0x58, 1);
	WR(v + 0x5c, 1u << 31 | 1 << 8 | 1 << 5, v + 0x60, 1 << 7 | 1 << 8 | 1 << 9 | 1 << 29);
	WR(v + 0x84, 0x101);
	for (uint32_t k = 0; k < 8; k++) {
		WR(v + 0x404 + 4 * k, k < 3 ? 0xaaa5aaa5 : k == 3 ? 0xaa55aaa5 : k < 7 ? 0xaa55aa55 : 0x0005aa55);
	}
	for (uint32_t k = 0; k < 17; k++) {
		WR(v + 0x424 + 4 * k, k < 16 ? 0xcccc1111 : 0x110);
	}
	WR(v + 0xc4, 0xffffffff, v + 0xb4, 31 << 2, v + 0xa4, ping, v + 0xac, pong);
	SET(v + 0x46c, 3);
	SET(v + 0x46c, 4);
	SET(v + 0x90, 0xc << 8);
	WR(v + 0xc8, 0xffffffff);
	CLR(v + 0x46c, 0xf0);
	WR(v + 0xb8, 682);
	SET(v + 0xb4, 2);
	WR(v + 0xcec, 2);
	WR(v + 0x80, 1);
	WR(v + 0x4ac, 2);
	WR(ROUTER + 0x248, 1 << 8);
}

/* ---- iOS's buffers ---- */

#define POOLS 32
#define FREE  128                                       /* a Live Photo keeps about 70 of the preview's */
static struct pool { uint32_t id, n, given, w, h, fmt, planes; IOSurfaceRef free[FREE]; } pools[POOLS];
static uint32_t npools;
static int want = -1;                                   /* the channel of the camera that is to run, or -1 */

static void
take(const uint8_t *b)
{
	uint32_t v[14], i;
	memcpy(v, b, sizeof(v));
	IOSurfaceRef s = IOSurfaceLookup(v[4]);
	if (s == NULL) {
		say("buffer %u: no such surface", v[4]);
		return;
	}
	for (i = 0; i < npools && pools[i].id != v[8]; i++) {
	}
	if (i == POOLS) {
		CFRelease(s);
		return;
	}
	struct pool *p = &pools[i];
	if (i == npools) {
		npools++;
	}
	if (p->given++ == 0) {
		p->id = v[8];
		p->w = (uint32_t)IOSurfaceGetWidth(s);
		p->h = (uint32_t)IOSurfaceGetHeight(s);
		p->fmt = IOSurfaceGetPixelFormat(s);
		p->planes = (uint32_t)IOSurfaceGetPlaneCount(s);
		say("pool %x: %u x %u, format %08x '%c%c%c%c', %u planes, %zu bytes; words %x %x %x %x %x %x %x %x", p->id, p->w, p->h, p->fmt,
		    p->fmt >> 24, p->fmt >> 16 & 255, p->fmt >> 8 & 255, p->fmt & 255, p->planes, IOSurfaceGetAllocSize(s),
		    v[5], v[6], v[7], v[8], v[9], v[10], v[11], v[12]);
	}
	if (p->given <= 20) {
		say("  buffer %u for pool %x: surface %u, words %x %x %x %x %x %x %x %x %x", p->given, p->id, v[4], v[5], v[6], v[7], v[8], v[9],
		    v[10], v[11], v[12], v[13]);
	}
	if (p->n < FREE) {
		p->free[p->n++] = s;
	} else {
		CFRelease(s);
	}
}

/* iOS stopped the camera: it gives all buffers again at the next start; an old one is unknown to it and its picture lost */
static void
forget(void)
{
	pthread_mutex_lock(&lock);
	for (uint32_t i = 0; i < npools; i++) {
		while (pools[i].n != 0) {
			CFRelease(pools[i].free[--pools[i].n]);
		}
		pools[i].given = 0;
	}
	pthread_mutex_unlock(&lock);
}

/* ---- raw picture -> 420f ---- */

#define BLACK 64                                        /* of 1023 */
/* parts of the picture (0...1): what is measured (op 0x815, with zoom only the middle), and after a tap what the finger pointed at */
struct area { double x, y, w, h; };
static struct area view = { 0, 0, 1, 1 }, bright, sharp;
static uint32_t aim = 3;                                /* op 0x8206: 3 focus by itself, 2 where the finger pointed, else leave it */
static double balance[3] = { 1.8, 1, 1.6 };
static uint8_t gamma8[1024];
static double means[3];                                 /* measured, over black, of 1023 */
/* a developed picture: brightness, and colours (Cb, Cr) for each point, or in a photo for each 2 x 2 points */
struct picture { uint8_t *luma, *chroma; uint32_t w, h; bool photo; };
/* how to develop: factors of the colours and matrix (1024 = 1), places of the colours in a square of 2 x 2 points */
struct look { int32_t gains[3], matrix[9]; int at_red, at_blue, at_g0, at_g1; double noise; };   /* variance of the noise = noise * (level over black + DARK) */
static struct look look;
static double digital = 1;                              /* when the sensor can do no more */

static void
curves(void)
{
	const double full = 1023.0 / (1023 - BLACK);
	for (int c = 0; c < 3; c++) {
		look.gains[c] = (int32_t)(1024 * full * digital * balance[c] / balance[1] + 0.5);
	}
	/* the matrix for the light, between those of the two nearest */
	const double at = balance[1] / balance[0];
	double m[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
	if (conf.nmatrix != 0) {
		uint32_t k = 0;
		while (k + 1 < conf.nmatrix && conf.matrix[k + 1].r < at) {
			k++;
		}
		const uint32_t n = k + 1 < conf.nmatrix ? k + 1 : k;
		double f = n != k ? (at - conf.matrix[k].r) / (conf.matrix[n].r - conf.matrix[k].r) : 0;
		f = f < 0 ? 0 : f > 1 ? 1 : f;
		for (int i = 0; i < 9; i++) {
			m[i] = conf.matrix[k].m[i] * (1 - f) + conf.matrix[n].m[i] * f;
		}
	}
	for (int i = 0; i < 9; i++) {
		look.matrix[i] = (int32_t)(1024 * m[i] + (m[i] < 0 ? -0.5 : 0.5));
	}
	for (int i = 0; i < 1024 && gamma8[1023] == 0; i++) {
		const double t = i / 1023.0, x = 1.7 * t / (1 + 0.7 * t);     /* lifts the dark and middle parts, keeps white */
		gamma8[i] = (uint8_t)(255 * (x < 0.018 ? 4.5 * x : 1.099 * __builtin_pow(x, 0.45) - 0.099) + 0.5);
	}
	for (int i = 0; i < 4; i++) {
		look.at_red = conf.order[i] == 'R' ? i : look.at_red;
		look.at_blue = conf.order[i] == 'B' ? i : look.at_blue;
	}
	look.at_g0 = conf.order[0] == 'G' ? 0 : 1;
	look.at_g1 = conf.order[2] == 'G' ? 2 : 3;
}

/* a line of the sensor: packed 10 bits, four high bytes and one with the low bits */
static void
unpack(uint16_t *restrict o, const uint8_t *restrict p, uint32_t w)
{
	for (uint32_t x = 0; x + 3 < w; x += 4, p += 5) {
		const uint32_t low = p[4];
		o[x] = (uint16_t)(p[0] << 2 | (low & 3));
		o[x + 1] = (uint16_t)(p[1] << 2 | (low >> 2 & 3));
		o[x + 2] = (uint16_t)(p[2] << 2 | (low >> 4 & 3));
		o[x + 3] = (uint16_t)(p[3] << 2 | low >> 6);
	}
}

static inline int32_t
within(int32_t v)
{
	return v < 0 ? 0 : v > 1023 ? 1023 : v;
}

/* a line of points: white made white, the sensor's colours turned into sRGB, the curve of a screen; o: three lines of 8 bits */
static void
finish(const struct look *k_, const uint16_t *restrict r, const uint16_t *restrict g, const uint16_t *restrict b, uint8_t *restrict R, uint8_t *restrict G, uint8_t *restrict B, uint32_t n)
{
	enum { N = 256 };
	int32_t t[3][N];
	const int32_t *M = k_->matrix, *gains = k_->gains;
	for (uint32_t x = 0; x < n; x += N) {
		const uint32_t k = n - x < N ? n - x : N;
		for (uint32_t i = 0; i < k; i++) {
			const int32_t a = within((r[x + i] - BLACK) * gains[0] >> 10), c = within((g[x + i] - BLACK) * gains[1] >> 10),
			    e = within((b[x + i] - BLACK) * gains[2] >> 10);
			t[0][i] = within((M[0] * a + M[1] * c + M[2] * e) >> 10);
			t[1][i] = within((M[3] * a + M[4] * c + M[5] * e) >> 10);
			t[2][i] = within((M[6] * a + M[7] * c + M[8] * e) >> 10);
		}
		for (uint32_t i = 0; i < k; i++) {
			R[x + i] = gamma8[t[0][i]];
			G[x + i] = gamma8[t[1][i]];
			B[x + i] = gamma8[t[2][i]];
		}
	}
}

/* full range BT.601 as iOS's 420f has it */
static void
brightness(uint8_t *restrict y, const uint8_t *restrict r, const uint8_t *restrict g, const uint8_t *restrict b, uint32_t n)
{
	for (uint32_t i = 0; i < n; i++) {
		y[i] = (uint8_t)((uint16_t)(r[i] * 77 + g[i] * 150 + b[i] * 29 + 128) >> 8);
	}
}

static void
colour(uint8_t *restrict c, const uint8_t *restrict r, const uint8_t *restrict g, const uint8_t *restrict b, uint32_t n)
{
	for (uint32_t i = 0; i < n; i++) {              /* 32896 = 128.5 * 256; the factors leave them within 0...65535 */
		c[2 * i] = (uint8_t)((uint16_t)(32895 - 43 * r[i] - 84 * g[i] + 127 * b[i]) >> 8);
		c[2 * i + 1] = (uint8_t)((uint16_t)(32895 + 127 * r[i] - 106 * g[i] - 21 * b[i]) >> 8);
	}
}

#define WIDEST 4608
enum { BANDS = 8 };

/* the preview: one point for each 2 x 2 sensor points */
static void
develop(const uint8_t *raw, uint32_t w, uint32_t h, uint32_t stride, struct picture *p)
{
	p->w = w / 2;
	p->h = h / 2;
	p->photo = false;
	dispatch_apply(BANDS, dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0), ^(size_t band) {
		uint16_t two[2][WIDEST], c[3][WIDEST / 2];
		uint8_t o[3][WIDEST / 2];
		const uint32_t n = p->w;
		for (uint32_t y = (uint32_t)(p->h * band / BANDS); y < p->h * (band + 1) / BANDS; y++) {
			unpack(two[0], raw + 2 * y * stride, w);
			unpack(two[1], raw + (2 * y + 1) * stride, w);
			const uint16_t *R = two[look.at_red / 2] + look.at_red % 2, *B = two[look.at_blue / 2] + look.at_blue % 2;
			const uint16_t *G0 = two[0] + look.at_g0, *G1 = two[1] + look.at_g1 % 2;
			for (uint32_t x = 0; x < n; x++) {
				c[0][x] = R[2 * x];
				c[1][x] = (uint16_t)((G0[2 * x] + G1[2 * x] + 1) / 2);
				c[2][x] = B[2 * x];
			}
			finish(&look, c[0], c[1], c[2], o[0], o[1], o[2], n);
			brightness(p->luma + y * n, o[0], o[1], o[2], n);
			colour(p->chroma + 2 * y * n, o[0], o[1], o[2], n);
		}
	});
}

/*
 * A photo: every point. Green where the sensor has none comes from its neighbours along the smoother direction, helped by the
 * point's own colour; red and blue from their difference to green, which changes slowly. A few lines at a time, so that they stay in
 * the processor's cache. Beyond the edges the picture is mirrored: the pattern of colours goes on.
 */
#define ROWS 64
#define EDGE 14                                         /* points beside a line */
#define MORE 11                                         /* lines above and below: 4 for the developing, 7 for the noise */
static uint32_t
mirrored(int32_t y, uint32_t h)
{
	return (uint32_t)(y < 0 ? -y : y >= (int32_t)h ? 2 * (int32_t)h - 2 - y : y);
}

/*
 * Less noise, before the colours are made. Each point becomes the mean of those with its colour around it (5 x 5 of them), as far as
 * the picture there is as bright as here. "As bright" is judged on a blurred picture (1 2 1 both ways: all colours have the same
 * share in it wherever it stands, and its noise is 3/8 of a point's) and by the noise the sensor has at that brightness.
 */
#define DARK 10
static int
smaller(const void *a, const void *b)
{
	const float x = *(const float *)a, y = *(const float *)b;
	return x < y ? -1 : x > y;
}

/*
 * How noisy a raw picture is, from itself: points of one colour in a row, how far the middle one is from the mean of the others, in
 * squares of 32 points. Most of that is the picture where it has detail, so the flattest squares count (the 15th of 100; by chance
 * they are about an eighth below the mean).
 */
static double
noise_of(const uint8_t *raw, uint32_t w, uint32_t h, uint32_t stride)
{
	enum { S = 32 };
	const uint32_t step = w / 48 / 4 * 4, nx = (w - 48) / step, ny = (h - 48) / step;
	float *v = malloc(sizeof(float) * nx * ny);
	uint32_t n = 0;
	for (uint32_t b = 0; v != NULL && b < nx * ny; b++) {
		const uint32_t x0 = 8 + b % nx * step, y0 = 8 + b / nx * step + b % 2;
		uint16_t l[S + 8];
		uint64_t sum = 0, level = 0;
		for (uint32_t y = 0; y < S; y += 2) {
			unpack(l, raw + (size_t)(y0 + y) * stride + x0 / 4 * 5, S + 8);
			for (uint32_t x = 2; x < S + 2; x++) {
				const int32_t d = l[x - 2] - 2 * l[x] + l[x + 2];
				sum += (uint64_t)(d * d);
				level += l[x];
			}
		}
		const double at = level / (S * S / 2.0) - BLACK;
		if (at > 10 && at < 700) {
			v[n++] = (float)(sum / 6.0 / (S * S / 2.0) / (at + DARK));
		}
	}
	double is = 0;
	if (n >= 20) {
		qsort(v, n, sizeof(*v), smaller);
		is = v[n * 15 / 100] * 1.13;
	}
	free(v);
	return is;
}

/* a point far beyond all eight around it that have its colour is an accident */
static void
tame(uint16_t *restrict o, const uint16_t *restrict l, size_t row, int32_t from, int32_t to)
{
	const uint16_t *restrict u = l - 2 * row, *restrict d = l + 2 * row;
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define MIN(a, b) ((a) < (b) ? (a) : (b))
	for (int32_t x = from; x < to; x++) {
		const uint16_t hi = MAX(MAX(MAX(l[x - 2], l[x + 2]), MAX(u[x], d[x])), MAX(MAX(u[x - 2], u[x + 2]), MAX(d[x - 2], d[x + 2])));
		const uint16_t lo = MIN(MIN(MIN(l[x - 2], l[x + 2]), MIN(u[x], d[x])), MIN(MIN(u[x - 2], u[x + 2]), MIN(d[x - 2], d[x + 2])));
		o[x] = MIN(l[x], (uint16_t)(hi + 4)) > lo ? MIN(l[x], (uint16_t)(hi + 4)) : lo;
	}
}

#define SAME 3.0                                        /* so many times the noise of the blurred picture is another brightness */
static void
calm(uint16_t *restrict o, const uint16_t *restrict l, const uint16_t *restrict b, size_t row, const uint16_t *reach, int32_t from, int32_t to)
{
	enum { N = 256 };
	int32_t sum[N], all[N];
	uint16_t t[N];
	for (int32_t x0 = from; x0 < to; x0 += N) {
		const int32_t n = to - x0 < N ? to - x0 : N;
		const uint16_t *restrict p = l + x0, *restrict q = b + x0;
		for (int32_t i = 0; i < n; i++) {
			t[i] = reach[q[i] >> 4];
			all[i] = t[i] + 1;
			sum[i] = 0;
		}
		for (int32_t dy = -4; dy <= 4; dy += 2) {
			for (int32_t dx = -4; dx <= 4; dx += 2) {
				if (dx == 0 && dy == 0) {
					continue;
				}
				const uint16_t *restrict pp = p + dy * (ptrdiff_t)row + dx, *restrict qq = q + dy * (ptrdiff_t)row + dx;
				for (int32_t i = 0; i < n; i++) {
					const int16_t d = (int16_t)(q[i] - qq[i]), e = (int16_t)(d < 0 ? -d : d), left = (int16_t)(t[i] - e), k = left > 0 ? left : 0;
					all[i] += k;
					sum[i] += k * (int16_t)(pp[i] - p[i]);
				}
			}
		}
		for (int32_t i = 0; i < n; i++) {
			o[x0 + i] = (uint16_t)(p[i] + (int32_t)__builtin_floorf((float)sum[i] / (float)all[i] + 0.5f));
		}
	}
}

/* green, sharper: what it has over its surroundings is made larger, except as much as noise has; not far beyond its neighbours */
#define SHARPER 1.2f
static void
sharpen(uint16_t *restrict o, const uint16_t *restrict g, size_t row_, const uint8_t *rest, uint32_t w)
{
	const ptrdiff_t row = (ptrdiff_t)row_;
	enum { N = 256 };
	int16_t c[N];
	for (uint32_t x0 = 0; x0 < w; x0 += N) {
		const uint32_t n = w - x0 < N ? w - x0 : N;
		const uint16_t *restrict p = g + x0, *restrict u = p - row, *restrict d = p + row, *restrict uu = u - row, *restrict dd = d + row;
		for (uint32_t i = 0; i < n; i++) {
			c[i] = rest[p[i] & 1023];
		}
		for (int32_t i = 0; i < (int32_t)n; i++) {
			const int32_t near = u[i] + d[i] + p[i - 1] + p[i + 1], corner = u[i - 1] + u[i + 1] + d[i - 1] + d[i + 1];
			const int32_t far = uu[i] + dd[i] + p[i - 2] + p[i + 2];
			const int32_t over = (12 * p[i] - 2 * near - corner + 0 * far) * 1 + (4 * p[i] - far);      /* 16 times */
			const int32_t a = over < 0 ? -over : over, b = a - 4 * c[i] > 0 ? a - 4 * c[i] : 0;
			const int32_t v = (int32_t)((float)(over < 0 ? -b : b) * (SHARPER / 16));
			int32_t lo = p[i] < u[i] ? p[i] : u[i], hi = p[i] > u[i] ? p[i] : u[i];
			lo = lo < d[i] ? lo : d[i];
			hi = hi > d[i] ? hi : d[i];
			lo = lo < p[i - 1] ? lo : p[i - 1];
			hi = hi > p[i - 1] ? hi : p[i - 1];
			lo = lo < p[i + 1] ? lo : p[i + 1];
			hi = hi > p[i + 1] ? hi : p[i + 1];
			const int32_t some = (hi - lo) / 4, z = p[i] + v;
			o[x0 + (uint32_t)i] = (uint16_t)within(z < lo - some ? lo - some : z > hi + some ? hi + some : z);
		}
	}
}

static bool
develop_photo(const uint8_t *raw, uint32_t w, uint32_t h, uint32_t stride, const struct look *k, struct picture *p)
{
	const uint32_t row = w + 2 * EDGE;
	__block bool ok = true;
	p->w = w;
	p->h = h;
	p->photo = true;
	uint16_t reach_[1024];
	uint8_t rest_[1024];
	for (int i = 0; i < 1024; i++) {
		const double level = i > BLACK ? i - BLACK : 0, noise = sqrt(k->noise * (level + DARK));
		reach_[i] = (uint16_t)(16 * SAME * 0.375 * noise + 0.5);
		rest_[i] = (uint8_t)(noise < 31 ? 8 * noise : 255);     /* of what is left, an eighth of it */
	}
	const uint16_t *reach = reach_;
	const uint8_t *rest = rest_;
	const bool less = k->noise > 0;
	dispatch_apply((h + ROWS - 1) / ROWS, dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^(size_t piece) {
		const int32_t first = (int32_t)piece * ROWS, last = first + ROWS < (int32_t)h ? first + ROWS : (int32_t)h;
		uint16_t *lines = malloc(2ul * row * (4 * (ROWS + 2 * MORE) + ROWS + 4) + 6ul * row);
		if (lines == NULL) {
			ok = false;
			return;
		}
		uint16_t *blurred = lines + (size_t)row * (ROWS + 2 * MORE), *quiet = blurred + (size_t)row * (ROWS + 2 * MORE);
		uint16_t *tamed = quiet + (size_t)row * (ROWS + 2 * MORE), *greens = tamed + (size_t)row * (ROWS + 2 * MORE), *mix = greens + (size_t)row * (ROWS + 4);
#define RAW(y)   (lines + (size_t)((y) - first + MORE) * row + EDGE)
#define TAME(y)  (tamed + (size_t)((y) - first + MORE) * row + EDGE)
#define BLUR(y)  (blurred + (size_t)((y) - first + MORE) * row + EDGE)
#define LINE(y)  ((less ? quiet : lines) + (size_t)((y) - first + MORE) * row + EDGE)
#define GREEN(y) (greens + (size_t)((y) - first + 2) * row + EDGE)
		for (int32_t y = first - MORE; y < last + MORE; y++) {
			uint16_t *l = RAW(y);
			unpack(l, raw + (size_t)mirrored(y, h) * stride, w);
			for (uint32_t x = 1; x <= EDGE; x++) {
				l[-(int32_t)x] = l[x];
				l[w - 1 + x] = l[w - 1 - x];
			}
		}
		for (int32_t y = first - MORE + 2; less && y < last + MORE - 2; y++) {
			tame(TAME(y), RAW(y), row, -EDGE + 2, (int32_t)w + EDGE - 2);
		}
		for (int32_t y = first - MORE + 3; less && y < last + MORE - 3; y++) {
			const uint16_t *restrict l = TAME(y), *restrict u = TAME(y - 1), *restrict d = TAME(y + 1);
			uint16_t *restrict b = BLUR(y);
			for (int32_t x = -EDGE + 3; x < (int32_t)w + EDGE - 3; x++) {   /* 16 times */
				b[x] = (uint16_t)(4 * l[x] + 2 * (l[x - 1] + l[x + 1] + u[x] + d[x]) + u[x - 1] + u[x + 1] + d[x - 1] + d[x + 1]);
			}
		}
		for (int32_t y = first - 4; less && y < last + 4; y++) {
			calm(LINE(y), TAME(y), BLUR(y), row, reach, -6, (int32_t)w + 6);
		}
		for (int32_t y = first - 2; y < last + 2; y++) {
			const uint16_t *restrict l = LINE(y), *restrict u = LINE(y - 1), *restrict d = LINE(y + 1), *restrict uu = LINE(y - 2), *restrict dd = LINE(y + 2);
			uint16_t *restrict o = GREEN(y);
			const int32_t green = (y & 1) ? k->at_g1 % 2 : k->at_g0;
			for (int32_t x = -3; x < (int32_t)w + 3; x++) {
				const int32_t ch = 2 * l[x] - l[x - 2] - l[x + 2], cv = 2 * l[x] - uu[x] - dd[x];
				const int32_t eh = abs(l[x - 1] - l[x + 1]) + abs(ch), ev = abs(u[x] - d[x]) + abs(cv);
				const int32_t vh = (l[x - 1] + l[x + 1]) * 2 + ch, vv = (u[x] + d[x]) * 2 + cv;         /* four times */
				const int32_t v = within((eh < ev ? 2 * vh : ev < eh ? 2 * vv : vh + vv) >> 3);
				/* the greens beside red and those beside blue differ a little: halfway to the four around, if they are near */
				const int32_t to = (u[x - 1] + u[x + 1] + d[x - 1] + d[x + 1] + 2) / 4 - l[x], far = to < 0 ? -to : to;
				const int32_t same = l[x] + (less && far * 8 <= rest[l[x] & 1023] ? to / 2 : 0);
				o[x] = (uint16_t)((x & 1) == green ? same : v);
			}
		}
		uint16_t *c[2] = { mix, mix + row }, *crisp = mix + 2 * row;
		uint8_t o[3][WIDEST], half[3][WIDEST / 2];
		for (int32_t y = first; y < last; y++) {
			const uint16_t *restrict g = GREEN(y);
			if (less) {
				sharpen(crisp, g, row, rest, w);
				g = crisp;
			}
			for (int q = 0; q < 2; q++) {           /* red, blue */
				const int at = q ? k->at_blue : k->at_red;
				const int32_t px = at % 2, a = (y & 1) == at / 2 ? y : y - 1, b = (y & 1) == at / 2 ? y : y + 1;
				const uint16_t *restrict sa = LINE(a), *restrict ga = GREEN(a), *restrict sb = LINE(b), *restrict gb = GREEN(b);
				uint16_t *restrict to = c[q];
				for (int32_t x = 0; x < (int32_t)w; x++) {
					const int32_t here = sa[x] - ga[x] + sb[x] - gb[x];
					const int32_t beside = sa[x - 1] - ga[x - 1] + sb[x - 1] - gb[x - 1] + sa[x + 1] - ga[x + 1] + sb[x + 1] - gb[x + 1];
					to[x] = (uint16_t)within(g[x] + (((x & 1) == px ? 2 * here : beside) >> 2));
				}
			}
			finish(k, c[0], g, c[1], o[0], o[1], o[2], w);
			brightness(p->luma + (size_t)y * w, o[0], o[1], o[2], w);
			if (y % 2 == 0) {
				for (int q = 0; q < 3; q++) {
					for (uint32_t x = 0; x < w / 2; x++) {
						half[q][x] = (uint8_t)((o[q][2 * x] + o[q][2 * x + 1] + 1) / 2);
					}
				}
				colour(p->chroma + (size_t)y / 2 * w, half[0], half[1], half[2], w / 2);
			}
		}
#undef RAW
#undef BLUR
#undef TAME
#undef LINE
#undef GREEN
		free(lines);
	});
	return ok;
}

/* turns the picture by 180 degrees: the last point becomes the first */
static void
turn(struct picture *p)
{
	const uint32_t n = p->w * p->h, nc = p->photo ? n / 4 : n;
	uint8_t *l = p->luma;
	uint16_t *c = (uint16_t *)(void *)p->chroma;
	dispatch_apply(BANDS, dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0), ^(size_t b) {
		for (uint32_t i = (uint32_t)(n / 2 * b / BANDS); i < n / 2 * (b + 1) / BANDS; i++) {
			const uint8_t t = l[i];
			l[i] = l[n - 1 - i];
			l[n - 1 - i] = t;
		}
		for (uint32_t i = (uint32_t)(nc / 2 * b / BANDS); i < nc / 2 * (b + 1) / BANDS; i++) {
			const uint16_t t = c[i];
			c[i] = c[nc - 1 - i];
			c[nc - 1 - i] = t;
		}
	});
}

static void
paint(IOSurfaceRef s, const struct picture *p)
{
	const uint32_t w = p->w, h = p->h;
	if (IOSurfaceGetPlaneCount(s) < 2 || IOSurfaceLock(s, 0, NULL) != 0) {
		return;
	}
	uint8_t *Y = IOSurfaceGetBaseAddressOfPlane(s, 0), *C = IOSurfaceGetBaseAddressOfPlane(s, 1);
	const uint32_t W = (uint32_t)IOSurfaceGetWidthOfPlane(s, 0), H = (uint32_t)IOSurfaceGetHeightOfPlane(s, 0);
	const uint32_t sx = (w << 16) / W, sy = (h << 16) / H, step = sx < sy ? sx : sy;
	const int32_t x0 = (int32_t)(((w << 16) - step * W) / 2), y0 = (int32_t)(((h << 16) - step * H) / 2);
	if (Y != NULL && C != NULL) {
		scale(Y, IOSurfaceGetBytesPerRowOfPlane(s, 0), W, H, p->luma, w, w, h, x0 + (int32_t)step / 2 - 32768, y0 + (int32_t)step / 2 - 32768, step, step, 1);
		if (p->photo) {                         /* the colours' plane has half as many points */
			scale(C, IOSurfaceGetBytesPerRowOfPlane(s, 1), W / 2, H / 2, p->chroma, w, w / 2, h / 2, x0 / 2 + (int32_t)step / 2 - 32768,
			    y0 / 2 + (int32_t)step / 2 - 32768, step, step, 2);
		} else {
			scale(C, IOSurfaceGetBytesPerRowOfPlane(s, 1), W / 2, H / 2, p->chroma, 2 * w, w, h, x0 + (int32_t)step - 32768,
			    y0 + (int32_t)step - 32768, 2 * step, 2 * step, 2);
		}
	}
	IOSurfaceUnlock(s, 0, NULL);
}

/* exposure: the measured part's brightness; first the time, then the gain */
static uint32_t lines, gain;                            /* as the sensor has them; 0: not told since it was switched on */
static bool fresh, settled;                             /* just started: larger steps; the brightness is about right */

static void
set_exposure(const struct mode *m, uint32_t l, uint32_t g)
{
	const uint32_t f = l + conf.spare > m->frame ? l + conf.spare : m->frame;
	if (conf.wide == 2) {
		(void)i2c((struct reg[]){ { conf.framereg, f, 0 }, { conf.lines, l, 0 }, { conf.gain, g, 0 } }, 3);
	} else {                                        /* OmniVision: registers of a byte, lines in sixteenths */
		(void)i2c((struct reg[]){ { conf.framereg, f >> 8, 0 }, { conf.framereg + 1, f & 255, 0 }, { conf.lines - 1, l >> 12, 0 },
		    { conf.lines, l >> 4 & 255, 0 }, { conf.lines + 1, l << 4 & 0xf0, 0 }, { conf.gain, g >> 8, 0 }, { conf.gain + 1, g & 255, 0 } }, 7);
	}
	lines = l;
	gain = g;
}

/*
 * More light, in this order: a longer time at 30 pictures a second; gain to 4; a longer time down to 15 a second; the rest of the
 * gain; at last the numbers are multiplied.
 */
#define SLOWER  2
#define DIGITAL 3.0
/* the most whole pulses of the lamps in l lines; less than one: in sunlight it does not matter */
static double
whole(double l, double pulse)
{
	return l < pulse ? l : (double)(uint32_t)(l / pulse) * pulse;
}

static void
expose(const struct mode *m, bool measured)
{
	static double e = 400;                          /* lines at gain 1; the last answer stays for the next start */
	const double aim_ = 200, mean = measured ? means[1] * digital : aim_, most_lines = m->frame - conf.spare;
	const double pulse = conf.mains != 0 && m->speed != 0 ? m->speed / (2.0 * conf.mains) : 1;
	const double top = whole(most_lines, pulse), longest = conf.framereg != 0 ? whole(SLOWER * most_lines, pulse) : top;
	const double k = aim_ / (mean < 2 ? 2 : mean), one = conf.one;
	settled = k < 1.25 && k > 0.8;
	if (k > 1.1 || k < 0.9) {
		e *= fresh ? (k > 6 ? 6 : k < 0.25 ? 0.25 : k) : k > 2 ? 1.6 : k < 0.5 ? 0.6 : __builtin_pow(k, 0.5);
	}
	const double sensor = longest * conf.most / one, most = sensor * DIGITAL;
	e = e < 4 ? 4 : e > most ? most : e;
	settled |= e >= most && !fresh;                 /* the first pictures may be black for another reason */
	double l = whole(e < top ? e : top, pulse), g = e / l;
	if (g > 4) {
		l = whole(e / 4 < longest ? e / 4 : longest, pulse);
		g = e / l;
	}
	const double d = g > conf.most / one ? g * one / conf.most : 1;
	const uint32_t gi = (uint32_t)(g / d * one), li = (uint32_t)l;
	if (d != digital) {
		digital = d;
		curves();
	}
	if (conf.lines != 0 && (li != lines || gi != gain)) {
		set_exposure(m, li, gi);
	}
}

/*
 * Brightness of the measured part, and white: points whose red/green and blue/green are near those of white paper in some light
 * (the maker's list) are taken as white or grey, and their average is made grey. Without such points the last answer stays.
 */
static double from_line;                                /* distance to the line of whites, for the log */

static double
nearest(double r, double b, double *wr, double *wb)
{
	double best = 1e9;
	for (uint32_t i = 0; i + 1 < conf.nwhite; i++) {
		const double dr = conf.white[i + 1].r - conf.white[i].r, db = conf.white[i + 1].b - conf.white[i].b;
		double t = ((r - conf.white[i].r) * dr + (b - conf.white[i].b) * db) / (dr * dr + db * db);
		t = t < 0 ? 0 : t > 1 ? 1 : t;
		const double x = conf.white[i].r + t * dr, y = conf.white[i].b + t * db, d = (r - x) * (r - x) + (b - y) * (b - y);
		if (d < best) {
			best = d;
			*wr = x;
			*wb = y;
		}
	}
	return __builtin_sqrt(best);
}

static void
measure(const uint8_t *raw, uint32_t w, uint32_t h, uint32_t stride)
{
	uint16_t two[2][WIDEST];
	double all[3] = { 0 }, part[3] = { 0 }, white[3] = { 0 };
	uint32_t n = 0, np = 0, nw = 0;
	struct area a = aim != 3 && bright.w > 0 ? bright : view;
	if (conf.turned != 0) {
		a.x = 1 - a.x - a.w;
		a.y = 1 - a.y - a.h;
	}
	const uint32_t x0 = (uint32_t)(a.x * w), x1 = (uint32_t)((a.x + a.w) * w), y0 = (uint32_t)(a.y * h), y1 = (uint32_t)((a.y + a.h) * h);
	for (uint32_t y = 0; y + 16 <= h; y += 16) {
		unpack(two[0], raw + y * stride, w);
		unpack(two[1], raw + (y + 1) * stride, w);
		for (uint32_t x = 0; x + 16 <= w; x += 16) {    /* four squares together: less noise */
			double c[3] = { 0 };
			uint32_t top = 0;
			for (uint32_t k = 0; k < 8; k += 2) {
				const uint32_t R = two[look.at_red / 2][x + k + look.at_red % 2], B = two[look.at_blue / 2][x + k + look.at_blue % 2], G = two[0][x + k + look.at_g0];
				c[0] += R;
				c[1] += G;
				c[2] += B;
				top = R > top ? R : top;
				top = G > top ? G : top;
				top = B > top ? B : top;
			}
			for (int i = 0; i < 3; i++) {
				c[i] = c[i] / 4 - BLACK;
				all[i] += c[i];
			}
			n++;
			if (x >= x0 && x < x1 && y >= y0 && y < y1) {
				part[1] += c[1];
				np++;
			}
			if (top < 960 && c[1] > 12 && c[0] > 2 && c[2] > 2) {
				double wr = 0, wb = 0;
				if (nearest(c[0] / c[1], c[2] / c[1], &wr, &wb) < 0.07) {
					for (int i = 0; i < 3; i++) {
						white[i] += c[i];
					}
					nw++;
				}
			}
		}
	}
	for (int i = 0; i < 3; i++) {
		means[i] = all[i] / n;
	}
	means[1] = np != 0 ? part[1] / np : means[1];
	if (conf.nwhite < 2) {                          /* no list: the average is grey */
		memcpy(white, all, sizeof(white));
		nw = n;
	}
	if (nw * 50 < n || white[0] <= 0 || white[1] <= 0 || white[2] <= 0) {
		return;
	}
	const double r = white[0] / white[1], b = white[2] / white[1];
	double wr, wb;
	from_line = conf.nwhite >= 2 ? nearest(r, b, &wr, &wb) : 0;     /* lamps are often greener than the list: r and b stay as measured */
	const double f = fresh ? 1 : balance[1] * r * balance[0] > 1.25 || balance[1] * r * balance[0] < 0.8 ? 0.25 : 0.08;
	balance[0] += (1 / r - balance[0]) * f;
	balance[2] += (1 / b - balance[2]) * f;
	curves();
}

/*
 * Focus. The lens goes from far to near, a step with each picture, and the picture's fine differences are added up; the place with the
 * most wins. What is seen in a picture is the lens's place of two pictures before. First big steps over the whole way, then small ones
 * about the best place: the sharp part is narrower than a big step. Again when iOS says a finger pointed somewhere, or when the
 * picture has changed and come to rest.
 */
#define STEPS 15
#define FINE  5                                         /* small steps in a big one */
static struct {
	int state;                                      /* 0 at rest, 1 big steps, 2 small steps, 3 going to the best place */
	uint32_t place, best, n, set[STEPS + 8], falling, quiet, moved, top_at, from, to, step;
	double v[STEPS + 8], most, top, rest, last, light;
	uint64_t began;
} focus;
static bool pointed;                                    /* a finger, since the last search */

static bool
lens(uint32_t place)
{
	static bool told;
	if (place == focus.place) {
		return true;
	}
	focus.place = place;
	const bool ok = conf.lens != 0 && strncmp(command("iw %x %x 1 1 3 %x 4 %x", conf.lensbus, conf.lens, place >> 8, place & 255), "ok", 2) == 0;
	if (!ok && !told) {
		say("lens: %s", reply);
		told = true;
	}
	return ok;
}

static double
sharpness(const uint8_t *raw, uint32_t w, uint32_t h, uint32_t stride)
{
	uint16_t l[WIDEST];
	double x0 = sharp.x, x1 = sharp.x + sharp.w, y0 = sharp.y, y1 = sharp.y + sharp.h, sum = 0, light = 0;
	if (aim == 3 || sharp.w <= 0) {                 /* the middle */
		x0 = view.x + 0.35 * view.w;
		x1 = view.x + 0.65 * view.w;
		y0 = view.y + 0.35 * view.h;
		y1 = view.y + 0.65 * view.h;
	}
	const uint32_t X0 = (uint32_t)(x0 * w) & ~3u, X1 = (uint32_t)(x1 * w), Y0 = (uint32_t)(y0 * h) & ~1u, Y1 = (uint32_t)(y1 * h);
	uint32_t n = 0;
	for (uint32_t y = Y0; y < Y1 && y < h; y += 4) {
		unpack(l, raw + y * stride, w);
		uint64_t a = 0, b = 0;
		for (uint32_t x = X0 + (uint32_t)look.at_g0; x + 4 < X1 && x + 4 < w; x += 2) {
			const int32_t d = l[x + 4] - l[x];
			a += (uint64_t)(d * d);
			b += l[x];
			n++;
		}
		sum += (double)a;
		light += (double)b;
	}
	if (n == 0) {
		return 0;
	}
	light = light / n - BLACK;
	focus.light = light < 1 ? 1 : light;
	return 1000 * sum / n / (focus.light * focus.light);
}

static void
sweep(int state, uint32_t from, uint32_t to, uint32_t step)
{
	focus.state = state;
	focus.n = focus.falling = 0;
	focus.top = 0;
	focus.from = from;
	focus.to = to;
	focus.step = step;
	(void)lens(from);
}

static void
refocus(const uint8_t *raw, uint32_t w, uint32_t h, uint32_t stride, uint32_t number)
{
	static double light;
	static char track[700];
	const uint32_t step = (conf.high_ - conf.low + STEPS - 1) / STEPS;
	if (conf.lens == 0 || (number < 30 && !settled) || number < 6) {
		return;
	}
	const double v = sharpness(raw, w, h, stride);
	const uint32_t i = focus.n++;
	switch (focus.state) {
	case 0: {
		const bool still = v < focus.last * 1.15 && v > focus.last * 0.87;
		const bool other = v > focus.rest * 1.5 || v < focus.rest * 0.67 || focus.light > light * 1.5 || focus.light < light * 0.67;
		focus.last = v;
		focus.quiet = still ? focus.quiet + 1 : 0;
		focus.moved = other ? focus.moved + 1 : 0;
		if (!pointed && focus.rest == 0 && !settled) {
			return;
		}
		if (!pointed && focus.rest != 0 && (focus.moved <= 8 || focus.quiet <= 5 || (aim != 2 && aim != 3))) {
			return;
		}
		if (!pointed && aim == 2) {
			aim = 3;                        /* what the finger pointed at is gone */
		}
		pointed = false;
		focus.began = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
		track[0] = 0;
		sweep(1, conf.low, conf.high_, step);
		return;
	}
	case 1:
	case 2: {
		if (i < (uint32_t)focus.state) {        /* the way to the first place; it is longer the second time */
			return;
		}
		const uint32_t q = i - (uint32_t)focus.state;
		uint32_t next = q == 0 ? focus.from : focus.set[q - 1] + focus.step;
		next = next > focus.to ? focus.to : next;
		focus.set[q] = next;
		(void)lens(next);
		if (q < 2) {
			return;
		}
		const uint32_t k = q - 2, at = focus.set[k];
		focus.v[k] = v;
		snprintf(track + strlen(track), sizeof(track) - strlen(track), " %u:%.1f", at, v);
		if (v > focus.top) {
			focus.top = v;
			focus.top_at = k;
			focus.falling = 0;
		} else if (v < focus.top * 0.75) {
			focus.falling++;
		}
		if (focus.falling < 3 && at < focus.to && q + 1 < STEPS + 8) {
			return;
		}
		/* between the steps: the top of a parabola through the best and its neighbours */
		const uint32_t b = focus.top_at;
		double off = 0, least = focus.top;
		if (b > 0 && b < k) {
			const double l = focus.v[b - 1], c = focus.v[b], d = focus.v[b + 1], curve = l - 2 * c + d;
			off = curve < 0 ? (l - d) / (2 * curve) : 0;
			off = off < -0.5 ? -0.5 : off > 0.5 ? 0.5 : off;
		}
		focus.best = (uint32_t)((double)focus.set[b] + off * focus.step);
		for (uint32_t n = 0; n <= k; n++) {
			least = focus.v[n] < least ? focus.v[n] : least;
		}
		if (focus.state == 1 && focus.top >= 1.15 * least) {
			snprintf(track + strlen(track), sizeof(track) - strlen(track), ";");
			sweep(2, focus.best > conf.low + step ? focus.best - step : conf.low,
			    focus.best + step < conf.high_ ? focus.best + step : conf.high_, step / FINE);
			return;
		}
		if (focus.state == 1) {      /* noise, or nothing to see: some metres away */
			focus.best = conf.low + (conf.high_ - conf.low) / 6;
		}
		focus.state = 3;
		focus.n = 0;
		(void)lens(focus.best);
		return;
	}
	default:
		if (i < 3) {
			return;
		}
		focus.most = v;
		break;
	}
	focus.state = 0;
	settled = false;                                /* nothing was measured meanwhile */
	focus.rest = focus.last = focus.most;
	focus.quiet = focus.moved = 0;
	light = focus.light;
	say("focus %s at %u (%.1f) in %u ms:%s", aim == 3 ? "in the middle" : "where the finger pointed", focus.best, focus.most,
	    (uint32_t)((clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - focus.began) / 1000000), track);
}

/* ---- the camera's own thread ---- */

static uint8_t *memory;
static uint32_t memory_pa, memory_size;

/*
 * Pools (the numbers iOS gets from tools/mkcamera.py's answers): 0 a picture's data, 1 preview, 2 photo, 8 a photo's data. A photo
 * goes back alone with data of pool 8: iOS drops it with data of pool 0.
 */
#define PHOTO(p) ((p)->id == 2 || (p)->id == 8)
static bool
photo_wanted(void)
{
	uint32_t ready = 0;
	pthread_mutex_lock(&lock);
	for (uint32_t i = 0; i < npools; i++) {
		ready += PHOTO(&pools[i]) && pools[i].n != 0;
	}
	pthread_mutex_unlock(&lock);
	return ready == 2;
}

static void
finished(uint32_t number, uint64_t when, const struct picture *p)
{
	const bool photo = p->photo;
	struct { uint32_t result, n; uint64_t v[16]; } a = { 0, 2, { 0 } };
	IOSurfaceRef got[14];
	uint32_t n = 0;
	pthread_mutex_lock(&lock);
	uint32_t ready = 0;
	for (uint32_t i = 0; i < npools; i++) {
		ready += PHOTO(&pools[i]) && pools[i].n != 0;
	}
	for (uint32_t i = 0; i < npools && n < 14 && (!photo || ready == 2); i++) {
		if (pools[i].n != 0 && PHOTO(&pools[i]) == photo) {
			got[n++] = pools[i].free[0];
			memmove(pools[i].free, pools[i].free + 1, --pools[i].n * sizeof(got[0]));
		}
	}
	pthread_mutex_unlock(&lock);
	for (uint32_t i = 0; i < n; i++) {
		a.v[a.n++] = IOSurfaceGetID(got[i]);
		if (IOSurfaceGetPlaneCount(got[i]) >= 2) {
			paint(got[i], p);
		} else if (IOSurfaceLock(got[i], 0, NULL) == 0) {
			/* the frame's data: {u32, u64 time, u32 number, u32 sections, u32 offset of each section or 0} */
			uint8_t *d = IOSurfaceGetBaseAddress(got[i]);
			const uint32_t sections = 0x36;
			memset(d, 0, IOSurfaceGetAllocSize(got[i]) < 0x4000 ? IOSurfaceGetAllocSize(got[i]) : 0x4000);
			memcpy(d + 4, &when, 8);
			memcpy(d + 12, &number, 4);
			memcpy(d + 16, &sections, 4);
			IOSurfaceUnlock(got[i], 0, NULL);
		}
	}
	const kern_return_t e = n ? IOConnectCallStructMethod(cam, 2, &a, 8 + 8 * a.n, NULL, NULL) : 0;
	if (photo && n != 0) {
		say("photo: picture %u, %u buffers handed back, %x", number, n, e);
	} else if (!photo && (number < 5 || number % 300 == 0)) {
		say("picture %u: %u buffers handed back, %x; mean R %u G %u B %u, white %.2f %.2f (%.3f off), %u lines, gain %x x %.1f, lens %u", number, n, e, (uint32_t)means[0], (uint32_t)means[1], (uint32_t)means[2],
		    balance[0], balance[2], from_line, lines, gain, digital, focus.place);
	}
	for (uint32_t i = 0; i < n; i++) {
		CFRelease(got[i]);
	}
}

#define DONE (1 << 8)                                   /* the front end's interrupt: a picture is in memory */
static uint32_t
row_of(const struct mode *m)
{
	return (m->w * 10 / 8 + 7) / 8 * 8;
}

/* waits for the end of a picture; when it was */
static kern_return_t
arrived(uint32_t ms, uint64_t *when)
{
	uint64_t in[3] = { FRONT + 0x6c, DONE, ms }, out[2] = { 0 };
	uint32_t n = 2;
	const kern_return_t e = IOConnectCallScalarMethod(cam, 3, in, 3, out, &n);
	if (e == 0) {
		WR(FRONT + 0x64, DONE, FRONT + 0x58, 1);
	}
	*when = out[1];
	return e;
}

/*
 * The receiver writes two pictures in turn. As soon as one is done its place is changed for the one longest unused, so that a picture
 * stays whole for as many more as there are places over two.
 */
enum { PLACES = 6 };
static struct { uint32_t n, size, at[2], next; } ring;

static void
places(const struct mode *m, uint32_t n)
{
	ring.size = row_of(m) * m->h;
	ring.n = memory_size / ring.size;
	ring.n = ring.n > n ? n : ring.n;
	ring.at[0] = 0;
	ring.at[1] = ring.n > 1 ? 1 : 0;
	ring.next = ring.n > 2 ? 2 : 0;
}

/* the picture that is done; done: which of the two it was */
static const uint8_t *
picture_done(uint32_t *done)
{
	const uint32_t half = rd(FRONT + 0x338) & 1 ? 0 : 1, at = ring.at[half];
	if (ring.n > 2) {
		WR(FRONT + (half ? 0xac : 0xa4), memory_pa + ring.next * ring.size);
		ring.at[half] = ring.next;
		do {
			ring.next = (ring.next + 1) % ring.n;
		} while (ring.next == ring.at[0] || ring.next == ring.at[1]);
	}
	IOConnectCallScalarMethod(cam, 4, (uint64_t[]){ at * ring.size, ring.size }, 2, NULL, NULL);
	*done = half;
	return memory + at * ring.size;
}

static void
forget_done(void)
{
	WR(FRONT + 0x64, DONE, FRONT + 0x58, 1);
}

/* stops the sensor, which ends its picture first */
static bool
halt(void)
{
	const struct reg off = { 0x100, 0, 0 };
	uint64_t when;
	forget_done();
	const bool ok = i2c(&off, 1);
	(void)arrived(100, &when);
	usleep(3000);
	return ok;
}

/* another mode of the stopped sensor; the receiver stays as it is */
static bool
change(const struct mode *from, const struct mode *m, uint32_t n)
{
	const struct reg go = { 0x100, conf.wide == 2 ? 0x100 : 1, 0 };
	if (m->kbit != from->kbit) {
		for (uint32_t k = 0; k <= conf.lanes; k++) {
			WR(0xc824000 + 0x1000 * conf.port + 0x100 * (k < conf.lanes ? 2 * k : 7) + 8, settle(m));
		}
	}
	places(m, n);
	WR(FRONT + 0xa4, memory_pa + ring.at[0] * ring.size, FRONT + 0xac, memory_pa + ring.at[1] * ring.size, FRONT + 0x80, 1, FRONT + 0x4ac, 2);
	forget_done();
	const bool ok = i2c(m->r, m->n);
	if (lines != 0) {
		set_exposure(m, lines, gain);
	}
	return i2c(&go, 1) && ok;
}

/* green over black, on average: a point of many */
static double
mean_of(const uint8_t *raw, const struct mode *m)
{
	uint16_t l[WIDEST];
	double sum = 0;
	uint32_t n = 0;
	for (uint32_t y = 0; y < m->h; y += 32) {
		unpack(l, raw + y * row_of(m), m->w);
		for (uint32_t x = (uint32_t)look.at_g0; x < m->w; x += 16, n++) {
			sum += l[x];
		}
	}
	const double v = sum / n - BLACK;
	return v < 1 ? 1 : v;
}

/*
 * A photo. In good light the sensor's mode with all points is switched on for a picture or two; in poor light the preview's mode is
 * better, which adds up four points each. The developing is done beside the preview, which goes on meanwhile.
 */
static _Atomic bool developing;

static void
photo(const struct mode *m, const uint8_t *raw, uint32_t number, uint64_t when)
{
	const struct mode *f = &conf.mode[0];
	const uint64_t t0 = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
	const double before = mean_of(raw, m);
	const bool all = f->w > m->w && row_of(f) * f->h <= memory_size && gain <= conf.full * conf.one;
	double after = before;
	uint32_t looked = 0;
	if (all) {
		(void)halt();
		(void)change(m, f, 1);
		for (; looked < 3; looked++) {
			if (arrived(400, &when) != 0) {
				say("photo: no picture in the mode with all points");
				after = 0;
				break;
			}
			IOConnectCallScalarMethod(cam, 4, (uint64_t[]){ 0, row_of(f) * f->h }, 2, NULL, NULL);
			const double v = mean_of(memory, f);
			if (looked != 0 && v < after * 1.05 && v > after * 0.95) {
				break;
			}
			after = v;
		}
		(void)halt();                   /* with a last picture, over the one looked at */
		IOConnectCallScalarMethod(cam, 4, (uint64_t[]){ 0, row_of(f) * f->h }, 2, NULL, NULL);
		raw = memory;
	}
	const struct mode *u = all && after != 0 ? f : m;
	const uint32_t size = row_of(u) * u->h;
	uint8_t *copy = all && after == 0 ? NULL : malloc(size);
	struct picture p = { malloc(u->w * u->h), malloc(u->w * u->h / 2), 0, 0, true };
	if (copy != NULL) {
		memcpy(copy, raw, size);
	}
	const uint64_t t1 = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
	if (all) {
		(void)change(f, m, PLACES);
	}
	if (copy == NULL || p.luma == NULL || p.chroma == NULL) {
		say("photo: no memory");
		free(copy);
		free(p.luma);
		free(p.chroma);
		return;
	}
	/* the modes may differ in brightness: as the preview was */
	struct look k = look;
	double by = u == f ? before / after : 1;
	by = by > 4 ? 4 : by < 0.7 ? 0.7 : by;
	for (int i = 0; i < 3; i++) {
		k.gains[i] = (int32_t)(k.gains[i] * by);
	}
	k.noise = noise_of(copy, u->w, u->h, row_of(u));
	const uint64_t t2 = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
	const uint32_t w = u->w, h = u->h, row = row_of(u);
	const bool turned = conf.turned != 0;
	developing = true;
	dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
		struct picture q = p;
		const uint64_t t3 = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
		if (develop_photo(copy, w, h, row, &k, &q)) {
			if (turned) {
				turn(&q);
			}
			const uint64_t t4 = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
			finished(number, when, &q);
			say("photo of %u x %u: brightness %.0f, preview's %.0f; %u looks; taken in %.0f ms, back in %.0f, developed in %.0f, written in %.0f; noise %.3f", w, h,
			    after, before, looked, (t1 - t0) / 1e6, (t2 - t1) / 1e6, (t4 - t3) / 1e6, (clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - t4) / 1e6, k.noise);
		}
		free(copy);
		free(q.luma);
		free(q.chroma);
		developing = false;
	});
}

static void
run(const struct mode *m)
{
	const uint32_t stride = row_of(m), size = stride * m->h;
	static struct picture p;
	if (memory == NULL || size * 2 > memory_size) {
		say("no memory for pictures");
		sleep(1);
		return;
	}
	free(p.luma);
	free(p.chroma);
	p.luma = calloc(1, m->w / 2 * (m->h / 2));
	p.chroma = calloc(2, m->w / 2 * (m->h / 2));
	if (p.luma == NULL || p.chroma == NULL || m->w > WIDEST) {
		say("no room");
		sleep(1);
		return;
	}
	curves();
	sensor_power(true);
	lines = gain = 0;
	receive();
	places(m, PLACES);
	receiver_on(m, memory_pa, memory_pa + size);
	const struct reg first = conf.init[0], go = { 0x100, conf.wide == 2 ? 0x100 : 1, 0 };
	bool ok = i2c(&first, 1) && usleep(10000) == 0 && i2c(conf.init + 1, conf.ninit - 1) && i2c(m->r, m->n);
	if (ok) {                                       /* with the last exposure: the sensor's own is black, and the answer to that was white */
		expose(m, false);
		ok = i2c(&go, 1);
	}
	say("sensor of channel %u started: %s", (uint32_t)(now - sensors), ok ? "yes" : "no");
	for (uint32_t i = 0; ok && i < conf.nlens; i++) {
		if (strncmp(command("iw %x %x 1 1 %x %x", conf.lensbus, conf.lens, conf.lensinit[i].reg, conf.lensinit[i].val), "ok", 2) != 0) {
			say("lens: %s", reply);
		}
		usleep(1000 + 1000 * conf.lensinit[i].ms);
	}
	memset(&focus, 0, sizeof(focus));
	view = (struct area){ 0, 0, 1, 1 };
	aim = 3;
	pointed = settled = false;
	fresh = true;
	uint32_t number = 0, late = 0;
	while (ok) {
		pthread_mutex_lock(&lock);
		ok = want == (int)(now - sensors);
		pthread_mutex_unlock(&lock);
		uint64_t when;
		const kern_return_t e = arrived(500, &when);
		if (!ok) {
			break;
		}
		if (e != 0) {
			say("no picture (%x): front end %08x %08x", e, rd(FRONT + 0x6c), rd(FRONT + 0x70));
			if (++late > 6) {
				break;
			}
			continue;
		}
		uint32_t done;
		const uint8_t *raw = picture_done(&done);
		const uint64_t t0 = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
		develop(raw, m->w, m->h, stride, &p);
		if (conf.turned != 0) {
			turn(&p);
		}
		const uint64_t t1 = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
		finished(number, when, &p);
		const uint64_t t2 = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
		if (!developing && focus.state == 0 && photo_wanted()) {
			photo(m, raw, number, when);
		} else {
			refocus(raw, m->w, m->h, stride, number);
			if (number % 3 == 2 && focus.state == 0) {
				measure(raw, m->w, m->h, stride);
				expose(m, true);
				if (fresh) {
					say("  picture %u: brightness %.0f: %u lines, gain %x x %.1f", number, means[1], lines, gain, digital);
				}
				fresh = number < 12;
			}
		}
		if (number < 5 || number % 300 == 0) {
			say("  half %u; developed in %.1f ms, handed on in %.1f ms", done, (t1 - t0) / 1e6, (t2 - t1) / 1e6);
		}
		number++;
	}
	(void)halt();
	receiver_off();
	sensor_power(false);
	say("camera off after %u pictures", number);
	pthread_mutex_lock(&lock);
	if (want == (int)(now - sensors) && number == 0) {
		want = -1;
	}
	pthread_mutex_unlock(&lock);
}

static void *
camera(void *arg)
{
	(void)arg;
	pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
	for (;;) {
		pthread_mutex_lock(&lock);
		while (want < 0) {
			pthread_cond_wait(&changed, &lock);
		}
		if (new_settings()) {
			settings();
		}
		if (now != &sensors[want]) {
			now = &sensors[want];
			balance[0] = 1.8;
			balance[2] = 1.6;
		}
		pthread_mutex_unlock(&lock);
		run(&conf.mode[conf.nmodes > 2 ? 2 : conf.nmodes - 1]);
	}
	return NULL;
}

static void
order(int on)
{
	pthread_mutex_lock(&lock);
	want = on;
	pthread_cond_signal(&changed);
	pthread_mutex_unlock(&lock);
}

static void
hex(const char *what, uint32_t a, uint32_t b, const uint8_t *d, size_t n)
{
	char t[3 * 192 + 1] = "";
	for (size_t i = 0; i < n && i < 192; i++) {
		snprintf(t + 2 * i + i / 4, 4, "%02x ", d[i]);
	}
	say("%s %x (%u) %s", what, a, b, t);
}

int
main(void)
{
	pthread_t t;
	(void)freopen("/private/var/sweet-camd.log", "w", stdout);
	pthread_create(&t, NULL, writer, NULL);
	pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
	int32_t limit[4] = { 400, 0, 400, 0 };
	if (memorystatus_control(7, getpid(), 0, limit, sizeof(limit)) != 0) {
		say("memory limit: not set");
	}
	io_service_t s = 0;
	for (int i = 0; i < 100 && s == 0; i++) {
		s = IOServiceGetMatchingService(0, IOServiceMatching("AppleH10CamIn"));
		if (s == 0) {
			sleep(1);
		}
	}
	kern_return_t e = s ? IOServiceOpen(s, mach_task_self(), 0x7377636d, &cam) : -1;
	if (e != 0) {
		say("no camera driver: %x", e);
		sleep(60);
		return 1;
	}
	(void)new_settings();
	const bool ok = settings();
	if (sscanf(command("m 1000000"), "%x %x", &memory_pa, &memory_size) == 2 && memory_size != 0) {
		mach_vm_address_t at = 0;
		mach_vm_size_t n = 0;
		e = IOConnectMapMemory64(cam, 0, mach_task_self(), &at, &n, kIOMapAnywhere);
		memory = e == 0 ? (uint8_t *)at : NULL;
		say("memory: %x bytes at %x, %x", memory_size, memory_pa, e);
	}
	pthread_create(&t, NULL, camera, NULL);
	uint32_t seen[64] = { 0 }, nseen = 0;
	for (;;) {
		uint8_t d[4096];
		size_t n = sizeof(d);
		uint64_t in = 5000, out[3] = { 0 };
		uint32_t no = 3;
		e = IOConnectCallMethod(cam, 1, &in, 1, NULL, 0, out, &no, d, &n);
		if (e != 0) {
			if (e != kIOReturnTimeout) {
				say("events: %x", e);
				sleep(1);
			}
			continue;
		}
		const uint32_t kind = (uint32_t)out[0], a = (uint32_t)out[1], b = (uint32_t)out[2];
		if (kind == 1) {
			hex("sel", a, b, d, n);
			const uint32_t channel = d[0] < CHANNELS && n >= 8 ? d[0] : 0;
			if (a == 0x3a) {
				if (ok && sensors[channel].nmodes != 0) {
					order((int)channel);
				}
			} else if (a == 0x3b) {
				pthread_mutex_lock(&lock);
				const bool this = want == (int)channel;
				pthread_mutex_unlock(&lock);
				if (this) {
					order(-1);
					forget();
				}
			}
		} else if (kind == 2) {
			uint16_t v[4] = { 0 };
			struct area r = { 0 };
			if (n >= 20) {                          /* in thousandths */
				memcpy(v, d + (a == 0x815 ? 12 : 16), n >= 24 || a == 0x815 ? sizeof(v) : 0);
				if (v[2] != 0 && v[3] != 0 && v[0] + v[2] <= 1000 && v[1] + v[3] <= 1000) {
					r = (struct area){ v[0] / 1000.0, v[1] / 1000.0, v[2] / 1000.0, v[3] / 1000.0 };
				}
			}
			if (a == 0x815 && r.w > 0) {
				view = r;
			} else if (a == 0x8200 && r.w > 0) {
				bright = r;
			} else if (a == 0x8401 && r.w > 0) {    /* one of 16 windows, by rows */
				if (d[12] == 0) {
					sharp = r;
				} else {
					sharp.w = r.x + r.w - sharp.x > sharp.w ? r.x + r.w - sharp.x : sharp.w;
					sharp.h = r.y + r.h - sharp.y > sharp.h ? r.y + r.h - sharp.y : sharp.h;
				}
			} else if (a == 0x8404) {               /* the windows are told */
				pointed = aim == 2;
			} else if (a == 0x8206 && n >= 16) {
				aim = d[12];
			}
			uint32_t k;
			for (k = 0; k < nseen && seen[k] != a; k++) {
			}
			if (show && (k == nseen || (a != 0x14 && a != 0x106 && a != 0x142))) {
				hex("op", a, b, d, n);
			}
			if (k == nseen && nseen < 64) {
				seen[nseen++] = a;
			}
		} else if (kind == 3) {
			pthread_mutex_lock(&lock);
			for (uint32_t i = 0; i < b && (i + 1) * 0x38 <= n; i++) {
				take(d + i * 0x38);
			}
			pthread_mutex_unlock(&lock);
		} else if (kind == 4) {
			say("a client of iOS's closed");
		}
	}
}
