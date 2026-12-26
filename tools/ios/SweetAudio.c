/*
 * SweetAudio.driver: the phone's speaker for iOS's audio server (mediaserverd), an audio server
 * plug-in in the public AudioServerPlugIn format: one output device with one stream, 48 kHz
 * stereo. The server mixes in 32 bit float; the plug-in writes 16 bit into the ring the kernel
 * shares (xnu iokit/Kernel/arm/SweetAudio.cpp, kernel 0317), and the kernel feeds the ADSP.
 * The microphone (kernel 0320) is a second, mono ring: opened when somebody reads the device's input
 * stream, closed a second after the last read or when the device stops.
 * Installed as /System/Library/Audio/Plug-Ins/HAL/SweetAudio.driver by sweet-gputest ("aud").
 */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreAudioTypes/CoreAudioTypes.h>
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <math.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

/* COM, as CFPlugInCOM.h has it on the Mac */
typedef SInt32 HRESULT;
typedef UInt32 ULONG;
typedef void *LPVOID;
typedef CFUUIDBytes REFIID;
#define S_OK            ((HRESULT)0)
#define E_NOINTERFACE   ((HRESULT)0x80000004)
#define IUnknownUUID    CFUUIDGetConstantUUIDWithBytes(NULL, 0, 0, 0, 0, 0, 0, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0x46)

/* IOKit */
typedef mach_port_t io_object_t;
extern CFMutableDictionaryRef IOServiceMatching(const char *);
extern io_object_t IOServiceGetMatchingService(mach_port_t, CFDictionaryRef);
extern kern_return_t IOServiceOpen(io_object_t, task_port_t, uint32_t, io_object_t *);
extern kern_return_t IOObjectRelease(io_object_t);
extern kern_return_t IOServiceClose(io_object_t);
extern kern_return_t IOConnectUnmapMemory64(mach_port_t, uint32_t, task_port_t, mach_vm_address_t);
extern kern_return_t IOConnectCallStructMethod(mach_port_t, uint32_t, const void *, size_t, void *, size_t *);
extern kern_return_t IOConnectMapMemory64(mach_port_t, uint32_t, task_port_t, mach_vm_address_t *, mach_vm_size_t *, uint32_t);

/* the plug-in interface (CoreAudio/AudioServerPlugIn.h, AudioHardwareBase.h) */
typedef UInt32 ObjID;
typedef struct { UInt32 sel, scope, elem; } Addr;
typedef struct { AudioStreamBasicDescription fmt; AudioValueRange rates; } RangedDesc;
typedef struct {
	UInt64 counter;
	UInt32 frames;
	AudioTimeStamp now, in, out;
	Float64 masterTicks, deviceTicks;
} CycleInfo;
typedef struct Host Host;
struct Host {
	OSStatus (*changed)(const Host *, ObjID, UInt32, const Addr *);
	void *copyStorage, *writeStorage, *deleteStorage, *requestChange;
};

enum { kPlugIn = 1, kDevice = 2, kStream = 3, kInput = 4, kMute = 5, kVolume = 6, kSource = 7, kClock = 8, kHawk = 9, kHawkIn = 10, kAmp = 11, kAmpIn = 12, kEarMute = 13, kEarVolume = 14, kHpMute = 15, kHpVolume = 16, kJack = 17 };   /* VirtualAudio wants the microphone on "Codec" too */
#define UID     "Codec"                 /* the name VirtualAudio.plugin knows the built-in sound device by */
#define RATE    48000.0
#define RING    16384u                  /* frames; also the period of the zero time stamps */
#define LATENCY 3072u                   /* kernel: a buffer of 512, 4 silent ones; the rest: ADSP (guess) */
#define MIC_RING 16384u                 /* frames */
#define MIC_BACK 1536u                  /* read this far behind: a buffer of 512, the kernel's polling, the ADSP (guess) */
#define kBadObject      '!obj'
#define kUnknown        'who?'
#define kBadSize        '!siz'
#define kIllegal        'nope'

static const Host *gHost;
static pthread_mutex_t gLock = PTHREAD_MUTEX_INITIALIZER;
static mach_port_t gConn;
static int16_t *_Atomic gRing;
static _Atomic int gWriting;
static pthread_mutex_t gMicLock = PTHREAD_MUTEX_INITIALIZER;
static const int16_t *_Atomic gMic;
static _Atomic int gMicReading, gMicRun;
static _Atomic UInt64 gMicZero, gReadAt;        /* when frame 0 was recorded; the last read */
static _Atomic UInt32 gMicPeak, gMicFrames, gMicEarly;
static UInt32 gRunning, gHawkRunning[2];
static _Atomic UInt64 gHawkZero[2];
static _Atomic UInt32 gPeak, gFrames;   /* since the start: the loudest sample passed on, and how many */
static _Atomic float gGuard;            /* the lowest gain the heat guard used */
/* Silent companions VirtualAudio looks for on iPhone10,3: "Hawking", a microphone needed beside every speaker route,
 * and "Speaker", the amplifier; without feedback inputs there, speaker protection runs open loop. */
#define IS_COMP(o) ((o) == kHawk || (o) == kAmp)
#define COMP(o)    ((o) >= kAmp)
static _Atomic UInt64 gZero, gSeed;
/* the speaker's volume: done here, on the samples. VirtualAudio numbers a codec's outputs by element: 1 headphones, 3 receiver, 4 speaker */
#define SPEAKER 4
#define RECEIVER 3
#define HEADPHONES 1
#define IS_MUTE(o) ((o) == kMute || (o) == kEarMute || (o) == kHpMute)
#define IS_VOLUME(o) ((o) == kVolume || (o) == kEarVolume || (o) == kHpVolume)
enum { oSpeaker, oEar, oHeadphones, OUTPUTS };          /* the kernel's numbers too */
#define OUT(o)     ((o) >= kHpMute ? oHeadphones : (o) >= kEarMute ? oEar : oSpeaker)  /* index into gMute and gDb */
static const UInt32 kElement[OUTPUTS] = { SPEAKER, RECEIVER, HEADPHONES };
static const char *const kOutName[OUTPUTS] = { "speaker", "earpiece", "headphones" };
#define DBMIN   -60.0f
static _Atomic UInt32 gMute[OUTPUTS] = { 0, 1, 1 };
static _Atomic float gDb[OUTPUTS];
static _Atomic UInt32 gOut;             /* where the sound goes: iOS unmutes the earpiece or the headphones for that, and leaves the speaker unmuted too */
static _Atomic UInt32 gJack;            /* a plug is in the headphone jack */
static double gTicks;                   /* per frame */
static _Atomic UInt32 gRefs = 1;

static void
say(const char *f, ...)
{
	char t[190];
	va_list ap;
	va_start(ap, f);
	int n = vsnprintf(t, sizeof(t), f, ap);
	va_end(ap);
	if (gConn && n > 0) {
		IOConnectCallStructMethod(gConn, 3, t, strlen(t), NULL, NULL);
	}
}

/* with gLock held */
static int
connect_kernel(void)
{
	if (gRing) {
		return 0;
	}
	io_object_t s = IOServiceGetMatchingService(0, IOServiceMatching("SweetAudio"));
	if (!s) {
		return -1;
	}
	kern_return_t r = gConn ? 0 : IOServiceOpen(s, mach_task_self(), 0, &gConn);
	IOObjectRelease(s);
	if (r) {
		gConn = 0;
		return r;
	}
	mach_vm_address_t a = 0;
	mach_vm_size_t z = 0;
	r = IOConnectMapMemory64(gConn, 0, mach_task_self(), &a, &z, 1 /* anywhere */);
	if (r || z < RING * 4) {
		say("ring not mapped: %#x, %llu bytes", r, z);
		return r ? r : -1;
	}
	gRing = (int16_t *)a;
	return 0;
}

/* with gLock held; the kernel takes one client at a time, so the connection stays open only while playing */
static void
disconnect_kernel(void)
{
	int16_t *r = gRing;
	gRing = NULL;
	if (r) {
		while (gWriting) {              /* a buffer is being written */
			usleep(100);
		}
		IOConnectUnmapMemory64(gConn, 0, mach_task_self(), (mach_vm_address_t)r);
	}
	if (gConn) {
		IOServiceClose(gConn);
		gConn = 0;
	}
}

/* one per run of the device: the microphone is on while its input is being read */
static void *
mic_thread(void *arg)
{
	int run = (int)(intptr_t)arg;
	mach_port_t conn = 0;
	mach_vm_address_t a = 0;
	UInt64 second = (UInt64)(gTicks * RATE), retry = 0;
	pthread_mutex_lock(&gMicLock);          /* the previous run's thread is done */
	while (1) {
		UInt64 now = mach_absolute_time(), at = gReadAt;
		int want = gMicRun == run && at && (now < at || now - at < second);
		if (want && !conn && now >= retry) {
			UInt64 t[2] = { 0, 0 };
			size_t n = sizeof(t);
			mach_vm_size_t z = 0;
			io_object_t s = IOServiceGetMatchingService(0, IOServiceMatching("SweetAudio"));
			kern_return_t r = s ? IOServiceOpen(s, mach_task_self(), 1, &conn) : -1;
			if (s) {
				IOObjectRelease(s);
			}
			if (r) {
				conn = 0;
			}
			r = r ? r : IOConnectMapMemory64(conn, 0, mach_task_self(), &a, &z, 1);
			r = r ? r : z < MIC_RING * 2 ? -1 : IOConnectCallStructMethod(conn, 0, NULL, 0, t, &n);
			fprintf(stderr, "SWEETMIC on: %#x\n", r);
			if (r == 0) {
				gMicZero = t[0];
				gMicPeak = gMicFrames = gMicEarly = 0;
				gMic = (const int16_t *)a;
			} else {
				retry = mach_absolute_time() + 2 * second;
				want = 0;
			}
		}
		if (!want && conn) {
			gMic = NULL;
			while (gMicReading) {
				usleep(100);
			}
			if (a) {
				IOConnectUnmapMemory64(conn, 0, mach_task_self(), a);
				a = 0;
			}
			IOServiceClose(conn);
			conn = 0;
			fprintf(stderr, "SWEETMIC off: %u frames read, loudest %u, %u too early\n", (unsigned)gMicFrames, (unsigned)gMicPeak,
			    (unsigned)gMicEarly);
		}
		if (gMicRun != run && !conn) {
			break;
		}
		usleep(10000);
	}
	pthread_mutex_unlock(&gMicLock);
	return NULL;
}

/* the server's input buffer for the device time "at", mono */
static void
mic_read(float *out, UInt32 n, Float64 at)
{
	gReadAt = mach_absolute_time();
	gMicReading++;
	const int16_t *ring = gMic;
	double f = ((double)gZero - (double)gMicZero) / gTicks + at - MIC_BACK;
	double have = ((double)gReadAt - (double)gMicZero) / gTicks - 512;
	if (ring && n <= MIC_RING / 4 && f >= 0) {
		UInt64 k0 = (UInt64)(f + 0.5);
		int peak = 0;
		gMicEarly += f + n > have;
		for (UInt32 k = 0; k < n; k++) {
			int v = ring[(k0 + k) % MIC_RING];
			out[k] = (float)v / 32768.0f;
			peak = abs(v) > peak ? abs(v) : peak;
		}
		gMicFrames += n;
		if ((UInt32)peak > gMicPeak) {
			gMicPeak = (UInt32)peak;
		}
	} else {
		memset(out, 0, n * 4);
	}
	gMicReading--;
}

/* ---- IUnknown ---- */
static struct Driver gDriver;
static struct Driver *gDriverPtr = &gDriver;

static HRESULT
query(void *self, REFIID iid, LPVOID *out)
{
	if (!out) {
		return kIllegal;
	}
	CFUUIDRef u = CFUUIDCreateFromUUIDBytes(NULL, iid);
	CFUUIDRef drv = CFUUIDGetConstantUUIDWithBytes(NULL, 0xEE, 0xA5, 0x77, 0x3D, 0xCC, 0x43, 0x49, 0xF1, 0x8E, 0x00, 0x8F,
	    0x96, 0xE7, 0xD2, 0x3B, 0x17);
	int ok = u && (CFEqual(u, IUnknownUUID) || CFEqual(u, drv));
	if (u) {
		CFRelease(u);
	}
	*out = ok ? self : NULL;
	if (!ok) {
		return E_NOINTERFACE;
	}
	gRefs++;
	return S_OK;
}
static ULONG add_ref(void *self) { return ++gRefs; }
static ULONG release(void *self) { return gRefs > 1 ? --gRefs : 1; }

/* ---- basics ---- */
/* waits in the kernel for a plug to come or go, and tells iOS; an older kernel has no such client: no jack then */
static void *
jack_thread(void *arg)
{
	mach_port_t conn = 0;
	io_object_t s = IOServiceGetMatchingService(0, IOServiceMatching("SweetAudio"));
	kern_return_t r = s ? IOServiceOpen(s, mach_task_self(), 2, &conn) : -1;
	if (s) {
		IOObjectRelease(s);
	}
	while (r == 0) {
		UInt32 was = gJack, in = was;
		size_t n = sizeof(in);
		r = IOConnectCallStructMethod(conn, 0, &was, sizeof(was), &in, &n);
		if (r == 0 && in != was) {
			Addr a = { 'bcvl', 'glob', 0 };
			gJack = in;
			fprintf(stderr, "SWEETJACK %s\n", in ? "plugged in" : "empty");
			if (gHost && gHost->changed) {
				gHost->changed(gHost, kJack, 1, &a);
			}
		}
	}
	fprintf(stderr, "SWEETJACK not watched: %#x\n", r);
	if (conn) {
		IOServiceClose(conn);
	}
	return NULL;
}

static OSStatus
initialize(void *self, const Host *host)
{
	pthread_t t;
	mach_timebase_info_data_t tb;
	mach_timebase_info(&tb);
	gTicks = 1e9 / RATE * tb.denom / tb.numer;
	gHost = host;
	pthread_mutex_lock(&gLock);
	int r = connect_kernel();
	say("plug-in initialized (%#x), %d ticks per frame", r, (int)(gTicks + 0.5));
	disconnect_kernel();
	pthread_mutex_unlock(&gLock);
	if (pthread_create(&t, NULL, jack_thread, NULL) == 0) {
		pthread_detach(t);
	}
	return 0;
}
static OSStatus create_device(void *s, CFDictionaryRef d, const void *c, ObjID *o) { return 'unop'; }
static OSStatus destroy_device(void *s, ObjID o) { return 'unop'; }
static OSStatus client(void *s, ObjID o, const void *c) { return o == kDevice || IS_COMP(o) ? 0 : kBadObject; }
static OSStatus config_change(void *s, ObjID o, UInt64 a, void *i) { return o == kDevice || IS_COMP(o) ? 0 : kBadObject; }

/* ---- properties: one function gives a property's value; the size alone with out NULL ---- */
static AudioStreamBasicDescription
format(ObjID o)
{
	UInt32 ch = o == kInput ? 1 : 2;        /* mono: the gain control in the iPhone X's microphone tuning takes nothing else */
	AudioStreamBasicDescription f = { RATE, kAudioFormatLinearPCM,
		kAudioFormatFlagIsFloat | kAudioFormatFlagsNativeEndian | kAudioFormatFlagIsPacked, 4 * ch, 1, 4 * ch, ch, 32, 0 };
	return f;
}

#define PUT(type, ...) do { type v_ = __VA_ARGS__; *size = sizeof(v_); \
	if (out) { if (room < sizeof(v_)) return kBadSize; memcpy(out, &v_, sizeof(v_)); } return 0; } while (0)
#define PUTSTR(s) do { *size = sizeof(CFStringRef); \
	if (out) { if (room < sizeof(CFStringRef)) return kBadSize; *(CFStringRef *)out = CFRetain(CFSTR(s)); } return 0; } while (0)

/* a list: as much as there is room for */
static OSStatus
list(const void *v, UInt32 n, UInt32 each, UInt32 room, UInt32 *size, void *out)
{
	*size = n * each;
	if (out) {
		UInt32 k = room / each < n ? room / each : n;
		memcpy(out, v, k * each);
		*size = k * each;
	}
	return 0;
}

static float scalar_of(float db) { return db <= DBMIN ? 0 : db >= 0 ? 1 : 1 - db / DBMIN; }
static float db_of(float x) { return x <= 0 ? DBMIN : x >= 1 ? 0 : DBMIN * (1 - x); }

static int
is_control(ObjID o)
{
	return (o >= kMute && o <= kClock) || (o >= kEarMute && o <= kJack);
}

/* the controls: the HAL turns a device's "mute", "volm", "ssrc" and "csrc" into these */
static OSStatus
control(ObjID o, const Addr *a, UInt32 qsize, const void *q, UInt32 room, UInt32 *size, void *out)
{
	UInt32 item = o == kSource ? 'imic' : 'i2sM';      /* the names VirtualAudio looks for */
	switch (a->sel) {
	case 'bcls':
		PUT(UInt32, IS_MUTE(o) || o == kJack ? 'togl' : IS_VOLUME(o) ? 'levl' : 'slct');
	case 'clas':
		PUT(UInt32, o == kJack ? 'jack' : IS_MUTE(o) ? 'mute' : IS_VOLUME(o) ? 'vlme' : o == kSource ? 'dsrc' : 'clck');
	case 'stdv':
		PUT(ObjID, kDevice);
	case 'ownd':
		return list(NULL, 0, sizeof(ObjID), room, size, out);
	case 'cscp':
		PUT(UInt32, o == kClock ? 'glob' : o == kSource ? 'inpt' : 'outp');
	case 'celm':
		PUT(UInt32, IS_MUTE(o) || IS_VOLUME(o) ? kElement[OUT(o)] : 0);
	}
	if (o == kJack && a->sel == 'bcvl') {
		PUT(UInt32, gJack);
	}
	if (IS_MUTE(o) && a->sel == 'bcvl') {
		PUT(UInt32, gMute[OUT(o)]);
	}
	if (IS_VOLUME(o)) {
		AudioValueRange r = { DBMIN, 0 };
		float in = 0;
		if (out && (a->sel == 'lcsd' || a->sel == 'lcds')) {
			if (room < sizeof(in)) {
				return kBadSize;
			}
			memcpy(&in, out, sizeof(in));
		}
		switch (a->sel) {
		case 'lcsv':
			PUT(float, scalar_of(gDb[OUT(o)]));
		case 'lcdv':
			PUT(float, gDb[OUT(o)]);
		case 'lcdr':
			PUT(AudioValueRange, r);
		case 'lcsd':
			PUT(float, db_of(in));
		case 'lcds':
			PUT(float, scalar_of(in));
		}
	}
	if (o == kSource || o == kClock) {
		switch (a->sel) {
		case 'scci':
		case 'scai':
			return list(&item, 1, sizeof(item), room, size, out);
		case 'scin':
			if (o == kClock) {
				PUTSTR("Internal");
			}
			PUTSTR("Microphone");
		}
	}
	return kUnknown;
}

/* tells the kernel, if it is connected; start_io() does it otherwise */
static void
send_output(void)
{
	UInt32 r = gOut;
	if (gConn) {
		kern_return_t e = IOConnectCallStructMethod(gConn, 4, &r, sizeof(r), NULL, NULL);
		if (e) {
			say("output %u: %#x", r, e);
		}
	}
}

static void
choose_output(void)
{
	UInt32 to = !gMute[oHeadphones] ? oHeadphones : !gMute[oEar] ? oEar : oSpeaker;
	if (to != gOut) {
		pthread_mutex_lock(&gLock);
		gOut = to;
		fprintf(stderr, "SWEETOUT %s\n", kOutName[to]);
		send_output();
		pthread_mutex_unlock(&gLock);
	}
}

static void
set_volume(ObjID o, float db, UInt32 mute)
{
	Addr a[2] = { { IS_MUTE(o) ? 'bcvl' : 'lcsv', 'glob', 0 }, { 'lcdv', 'glob', 0 } };
	if (IS_MUTE(o)) {
		gMute[OUT(o)] = mute != 0;
		choose_output();
	} else {
		gDb[OUT(o)] = db != db || db < DBMIN ? DBMIN : db > 0 ? 0 : db;
	}
	float now = gDb[OUT(o)];
	fprintf(stderr, "SWEETVOL %s: %d.%d dB, mute %u\n", kOutName[OUT(o)], (int)now, (int)(-now * 10) % 10, gMute[OUT(o)]);
	if (gHost && gHost->changed) {
		gHost->changed(gHost, o, IS_MUTE(o) ? 1 : 2, a);
	}
}

static OSStatus
value(ObjID o, const Addr *a, UInt32 qsize, const void *q, UInt32 room, UInt32 *size, void *out)
{
	static const ObjID devs[3] = { kDevice, kHawk, kAmp }, strs[2] = { kStream, kInput }, hstr[2] = { kHawkIn, kAmpIn };
	const int hawk = o >= kHawk && o <= kAmpIn, comp = COMP(o);
	int input = a->scope == 'inpt' || o == kInput || hawk, all = a->scope == 'glob';
	if (is_control(o)) {
		return control(o, a, qsize, q, room, size, out);
	}
	if (o != kPlugIn && o != kDevice && o != kStream && o != kInput && !hawk) {
		return kBadObject;
	}
	switch (a->sel) {
	case 'bcls':
		PUT(UInt32, 'aobj');
	case 'clas':
		PUT(UInt32, o == kPlugIn ? 'aplg' : o == kDevice || IS_COMP(o) ? 'adev' : 'astr');
	case 'stdv':
		PUT(ObjID, o == kPlugIn ? 0 : o == kDevice || IS_COMP(o) ? kPlugIn : o == kHawkIn ? kHawk : o == kAmpIn ? kAmp : kDevice);
	case 'lmak':
		PUTSTR("Sweet");
	}
	if (o == kPlugIn) {
		switch (a->sel) {
		case 'ownd':
		case 'dev#':
			return list(devs, 3, sizeof(ObjID), room, size, out);
		case 'uidd': {
			ObjID r = 0;
			if (out && qsize == sizeof(CFStringRef) && q && CFEqual(*(CFStringRef *)q, CFSTR(UID))) {
				r = kDevice;
			} else if (out && qsize == sizeof(CFStringRef) && q && CFEqual(*(CFStringRef *)q, CFSTR("Hawking"))) {
				r = kHawk;
			} else if (out && qsize == sizeof(CFStringRef) && q && CFEqual(*(CFStringRef *)q, CFSTR("Speaker"))) {
				r = kAmp;
			}
			PUT(ObjID, r);
		}
		case 'rsrc':
			PUTSTR("");
		}
		return kUnknown;
	}
	if (o == kDevice || IS_COMP(o)) {
		static const ObjID own[] = { kInput, kSource, kStream, kMute, kVolume, kEarMute, kEarVolume, kHpMute, kHpVolume, kJack, kClock };
		switch (a->sel) {
		case 'ownd':
			if (hawk) {
				return list(&hstr[comp], a->scope != 'outp', sizeof(ObjID), room, size, out);
			}
			return list(own + (all || input ? 0 : 2), all ? 11 : input ? 2 : 8, sizeof(ObjID), room, size, out);
		case 'stm#':
			if (hawk) {
				return list(&hstr[comp], a->scope != 'outp', sizeof(ObjID), room, size, out);
			}
			return list(strs + (input ? 1 : 0), all ? 2 : 1, sizeof(ObjID), room, size, out);
		case 'lnam':
			if (hawk) {
				if (comp) {
					PUTSTR("Speaker");
				}
				PUTSTR("Hawking");
			}
			PUTSTR("Speaker");
		case 'uid ':
			if (hawk) {
				if (comp) {
					PUTSTR("Speaker");
				}
				PUTSTR("Hawking");
			}
			PUTSTR(UID);
		case 'muid':
			PUTSTR("SweetAudio Speaker");
		case 'cust': {                          /* the system passes only declared ones on: selector, type, qualifier's type */
			static const UInt32 head[3] = { 'head', 'plst', 0 };
			return list(head, !hawk, sizeof(head), room, size, out);
		}
		case 'head':                            /* what is in the jack: no details, plain headphones; without it VirtualAudio refuses them */
			if (hawk) {
				break;
			}
			*size = sizeof(CFDictionaryRef);
			if (out) {
				if (room < sizeof(CFDictionaryRef)) {
					return kBadSize;
				}
				*(CFDictionaryRef *)out = CFDictionaryCreate(NULL, NULL, NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
			}
			return 0;
		case 'tran':
			PUT(UInt32, 'bltn');
		case 'akin':
			return list(devs + (hawk ? 1 + comp : 0), 1, sizeof(ObjID), room, size, out);
		case 'clkd':
			PUT(UInt32, 0);
		case 'livn':
			PUT(UInt32, 1);
		case 'goin':
			PUT(UInt32, (hawk ? gHawkRunning[comp] : gRunning) != 0);
		case 'dflt':
		case 'sflt':
			PUT(UInt32, !hawk);
		case 'ltnc':
			PUT(UInt32, hawk ? 0 : input ? MIC_BACK : LATENCY);
		case 'saft':
			PUT(UInt32, input ? 0 : 256);
		case 'ctrl':
			if (hawk) {
				return list(NULL, 0, sizeof(ObjID), room, size, out);
			}
{
			static const ObjID c[] = { kMute, kVolume, kEarMute, kEarVolume, kHpMute, kHpVolume, kJack, kSource, kClock };
			return list(c, 9, sizeof(ObjID), room, size, out);
		}
		case 'nsrt':
			PUT(Float64, RATE);
		case 'nsr#': {
			AudioValueRange r = { RATE, RATE };
			return list(&r, 1, sizeof(r), room, size, out);
		}
		case 'hidn':
			PUT(UInt32, 0);
		case 'ring':
			PUT(UInt32, RING);
		case 'clok':
			PUT(UInt32, 'raww');            /* the time stamps are exact */
		case 'cstb':
			PUT(UInt32, 1);
		case 'dch2': {
			UInt32 c[2] = { 1, input && !hawk ? 1 : 2 };
			return list(c, 2, sizeof(UInt32), room, size, out);
		}
		case 'srnd': {
			AudioChannelLayout l;
			memset(&l, 0, sizeof(l));
			l.mChannelLayoutTag = input && !hawk ? kAudioChannelLayoutTag_Mono : kAudioChannelLayoutTag_Stereo;
			PUT(AudioChannelLayout, l);
		}
		}
		return kUnknown;
	}
	switch (a->sel) {
	case 'ownd':
		return list(NULL, 0, sizeof(ObjID), room, size, out);
	case 'lnam':
		if (input) {
			PUTSTR("Microphone");
		}
		PUTSTR("Speaker Output");
	case 'sact':
		PUT(UInt32, 1);
	case 'sdir':
		PUT(UInt32, input);
	case 'term':
		PUT(UInt32, input ? 'micr' : 'spkr');
	case 'schn':
		PUT(UInt32, 1);
	case 'ltnc':
		PUT(UInt32, 0);
	case 'sfmt':
	case 'pft ':
		PUT(AudioStreamBasicDescription, format(o));
	case 'sfma':
	case 'pfta': {
		RangedDesc r = { format(o), { RATE, RATE } };
		return list(&r, 1, sizeof(r), room, size, out);
	}
	}
	return kUnknown;
}

/* prints each property the plug-in does not have once, with the call that wanted it */
static void
missing(const char *call, ObjID o, const Addr *a)
{
	static struct { ObjID o; Addr a; char c; } seen[128];
	static int n;
	for (int i = 0; i < n; i++) {
		if (seen[i].o == o && seen[i].c == call[0] && !memcmp(&seen[i].a, a, sizeof(*a))) {
			return;
		}
	}
	if (n < 128) {
		seen[n].o = o;
		seen[n].a = *a;
		seen[n++].c = call[0];
	}
#define CC(x) (char)((x) >> 24), (char)((x) >> 16), (char)((x) >> 8), (char)(x)
	fprintf(stderr, "SWEETMISS %s object %u '%c%c%c%c' scope '%c%c%c%c' element %u\n", call, (unsigned)o,
	    CC(a->sel), CC(a->scope), (unsigned)a->elem);
}

static Boolean
has_property(void *s, ObjID o, pid_t p, const Addr *a)
{
	UInt32 n;
	int ok = a && value(o, a, 0, NULL, 0, &n, NULL) == 0;
	if (a && !ok) {
		missing("has", o, a);
	}
	return ok;
}

static OSStatus
is_settable(void *s, ObjID o, pid_t p, const Addr *a, Boolean *yes)
{
	UInt32 n;
	if (!a || !yes) {
		return kIllegal;
	}
	OSStatus r = value(o, a, 0, NULL, 0, &n, NULL);
	if (r == kUnknown) {
		missing("canset", o, a);
	}
	*yes = r == 0 && o != kJack && (is_control(o) ? a->sel == 'bcvl' || a->sel == 'lcsv' || a->sel == 'lcdv' || a->sel == 'scci' :
	    ((o == kDevice || IS_COMP(o)) && a->sel == 'nsrt') || ((o == kStream || o == kInput || o == kHawkIn || o == kAmpIn) && (a->sel == 'sfmt' || a->sel == 'pft ' || a->sel == 'sact')));
	return r;
}

static OSStatus
get_size(void *s, ObjID o, pid_t p, const Addr *a, UInt32 qs, const void *q, UInt32 *size)
{
	OSStatus r = a && size ? value(o, a, qs, q, 0, size, NULL) : kIllegal;
	if (r == kUnknown) {
		missing("size", o, a);
	}
	return r;
}

static OSStatus
get_data(void *s, ObjID o, pid_t p, const Addr *a, UInt32 qs, const void *q, UInt32 room, UInt32 *size, void *out)
{
	OSStatus r = a && size && out ? value(o, a, qs, q, room, size, out) : kIllegal;
	if (r == kUnknown) {
		missing("get", o, a);
	}
	return r;
}

/* there is one rate and one format: setting them is allowed, to themselves */
static OSStatus
set_data(void *s, ObjID o, pid_t p, const Addr *a, UInt32 qs, const void *q, UInt32 n, const void *v)
{
	Boolean yes = 0;
	OSStatus r = is_settable(s, o, p, a, &yes);
	if (r || !yes || !v) {
		return r ? r : kIllegal;
	}
	if (is_control(o)) {
		float x;
		UInt32 w;
		if (n != 4) {
			return kBadSize;
		}
		memcpy(&x, v, 4);
		memcpy(&w, v, 4);
		if (IS_MUTE(o) || IS_VOLUME(o)) {
			set_volume(o, a->sel == 'lcsv' ? db_of(x) : x, w);
		} else {
			fprintf(stderr, "SWEETSEL object %u item %08x\n", (unsigned)o, (unsigned)w);
		}
		return 0;
	}
	if (a->sel == 'nsrt') {
		return n == sizeof(Float64) && *(const Float64 *)v == RATE ? 0 : kIllegal;
	}
	if (a->sel == 'sact') {
		return 0;
	}
	const AudioStreamBasicDescription *f = v;
	return n == sizeof(*f) && f->mSampleRate == RATE && f->mFormatID == kAudioFormatLinearPCM && f->mChannelsPerFrame == format(o).mChannelsPerFrame &&
	    f->mBitsPerChannel == 32 ? 0 : '!dat';
}

/* ---- playing ---- */
static OSStatus
start_io(void *s, ObjID o, UInt32 c)
{
	OSStatus r = 0;
	if (IS_COMP(o)) {
		pthread_mutex_lock(&gLock);
		if (gHawkRunning[COMP(o)]++ == 0) {
			gHawkZero[COMP(o)] = mach_absolute_time();
			gSeed++;
		}
		pthread_mutex_unlock(&gLock);
		return 0;
	}
	if (o != kDevice) {
		return kBadObject;
	}
	pthread_mutex_lock(&gLock);
	if (gRunning == 0) {
		UInt64 a[2] = { 0, 0 };
		size_t n = sizeof(a);
		int e = connect_kernel();
		if (e == 0) {
			send_output();
		}
		if (e || IOConnectCallStructMethod(gConn, 0, NULL, 0, a, &n)) {
			r = 'stop';
			disconnect_kernel();
		} else {
			gZero = a[0];
			gSeed++;
			gPeak = gFrames = 0;
			gGuard = 1;
			say("start");
			pthread_t t;
			gReadAt = 0;
			if (pthread_create(&t, NULL, mic_thread, (void *)(intptr_t)++gMicRun) == 0) {
				pthread_detach(t);
			}
		}
	}
	if (r == 0) {
		gRunning++;
	}
	pthread_mutex_unlock(&gLock);
	return r;
}

static OSStatus
stop_io(void *s, ObjID o, UInt32 c)
{
	if (IS_COMP(o)) {
		pthread_mutex_lock(&gLock);
		gHawkRunning[COMP(o)] -= gHawkRunning[COMP(o)] > 0;
		pthread_mutex_unlock(&gLock);
		return 0;
	}
	if (o != kDevice) {
		return kBadObject;
	}
	pthread_mutex_lock(&gLock);
	if (gRunning > 0 && --gRunning == 0) {
		gMicRun++;
		IOConnectCallStructMethod(gConn, 1, NULL, 0, NULL, NULL);
		say("stop: %u frames, loudest sample %u of 32767, %s, volume %.1f dB%s, heat guard %.2f", gFrames, gPeak, kOutName[gOut], gDb[gOut], gMute[gOut] ? ", muted" : "", (double)gGuard);
		disconnect_kernel();
	}
	pthread_mutex_unlock(&gLock);
	return 0;
}

static OSStatus
zero_time(void *s, ObjID o, UInt32 c, Float64 *sample, UInt64 *host, UInt64 *seed)
{
	if (o != kDevice && !IS_COMP(o)) {
		return kBadObject;
	}
	UInt64 z = IS_COMP(o) ? gHawkZero[COMP(o)] : gZero, now = mach_absolute_time();
	UInt64 k = now > z ? (UInt64)((double)(now - z) / (gTicks * RING)) : 0;
	*sample = (Float64)(k * RING);
	*host = z + (UInt64)((double)(k * RING) * gTicks + 0.5);
	*seed = gSeed;
	return 0;
}

static OSStatus
will_do(void *s, ObjID o, UInt32 c, UInt32 op, Boolean *will, Boolean *inplace)
{
	if (will) {
		*will = op == 'rite' || op == 'read';
	}
	if (inplace) {
		*inplace = 1;
	}
	return o == kDevice || IS_COMP(o) ? 0 : kBadObject;
}
static OSStatus io_edge(void *s, ObjID o, UInt32 c, UInt32 op, UInt32 n, const CycleInfo *i) { return 0; }

static OSStatus
do_io(void *s, ObjID o, ObjID st, UInt32 c, UInt32 op, UInt32 n, const CycleInfo *i, void *buf, void *buf2)
{
	if (op == 'read' && buf) {
		if (o == kDevice && i) {
			mic_read(buf, n, i->in.mSampleTime);
		} else {
			memset(buf, 0, n * 8);
		}
		return 0;
	}
	if (op != 'rite' || !buf || !i || i->out.mSampleTime < 0) {
		return 0;
	}
	gWriting++;
	int16_t *ring = gRing;
	if (!ring) {
		gWriting--;
		return 0;
	}
	static float now = 1;                   /* the gain in use: moves to the wanted one without a click */
	const float *f = buf, db = gDb[gOut], want = gMute[gOut] || db <= DBMIN ? 0 : powf(10, db / 20);
	UInt64 at = (UInt64)i->out.mSampleTime;
	if (n > RING) {
		n = RING;
	}
	/*
	 * No speaker protection runs on this phone (Android: Maxim DSM), so what this small speaker cannot play
	 * anyway but would move its cone the most is taken out: 2nd order Butterworth high-pass, 200 Hz at 48 kHz.
	 */
	static const float B = 0.98165826f, A1 = -1.96298016f, A2 = 0.96365290f;
	static float z[2][2];
	/* and against coil heat: the average power over about a second stays at or below -6 dB of full scale (RMS) */
	static const float HEAT = 0.25f;
	static float heat;
	const int phones = gOut == oHeadphones; /* neither is for them: all the bass, and no coil to save */
	float guard = !phones && heat > HEAT ? sqrtf(HEAT / heat) : 1, sum = 0;
	int peak = 0;
	for (UInt32 k = 0; k < n; k++) {
		now += (want - now) * 0.005f;
		int16_t *p = ring + 2 * ((at + k) % RING);
		for (int ch = 0; ch < 2; ch++) {
			float in = f[2 * k + (UInt32)ch], x;
			in = in == in ? fminf(fmaxf(in, -4), 4) : 0;
			x = B * in + z[ch][0];
			z[ch][0] = -2 * B * in - A1 * x + z[ch][1];
			z[ch][1] = B * in - A2 * x;
			x = (phones ? in : x) * now;
			sum += fminf(x * x, 1);
			x *= guard * 32767.0f;
			p[ch] = x >= 32767.0f ? 32767 : x <= -32768.0f ? -32768 : x == x ? (int16_t)x : 0;
			peak = abs(p[ch]) > peak ? abs(p[ch]) : peak;
		}
	}
	if (n) {
		float a = fminf(n / (float)RATE, 1);
		heat += (sum / (2 * n) - heat) * a;
		if (guard < gGuard) {
			gGuard = guard;
		}
	}
	gFrames += n;
	if ((UInt32)peak > gPeak) {
		gPeak = (UInt32)peak;
	}
	gWriting--;
	return 0;
}

static struct Driver {
	void *reserved;
	HRESULT (*query)(void *, REFIID, LPVOID *);
	ULONG (*add_ref)(void *), (*release)(void *);
	OSStatus (*initialize)(void *, const Host *);
	OSStatus (*create_device)(void *, CFDictionaryRef, const void *, ObjID *);
	OSStatus (*destroy_device)(void *, ObjID);
	OSStatus (*add_client)(void *, ObjID, const void *), (*remove_client)(void *, ObjID, const void *);
	OSStatus (*perform_change)(void *, ObjID, UInt64, void *), (*abort_change)(void *, ObjID, UInt64, void *);
	Boolean (*has)(void *, ObjID, pid_t, const Addr *);
	OSStatus (*settable)(void *, ObjID, pid_t, const Addr *, Boolean *);
	OSStatus (*size)(void *, ObjID, pid_t, const Addr *, UInt32, const void *, UInt32 *);
	OSStatus (*get)(void *, ObjID, pid_t, const Addr *, UInt32, const void *, UInt32, UInt32 *, void *);
	OSStatus (*set)(void *, ObjID, pid_t, const Addr *, UInt32, const void *, UInt32, const void *);
	OSStatus (*start)(void *, ObjID, UInt32), (*stop)(void *, ObjID, UInt32);
	OSStatus (*zero)(void *, ObjID, UInt32, Float64 *, UInt64 *, UInt64 *);
	OSStatus (*will)(void *, ObjID, UInt32, UInt32, Boolean *, Boolean *);
	OSStatus (*begin)(void *, ObjID, UInt32, UInt32, UInt32, const CycleInfo *);
	OSStatus (*io)(void *, ObjID, ObjID, UInt32, UInt32, UInt32, const CycleInfo *, void *, void *);
	OSStatus (*end)(void *, ObjID, UInt32, UInt32, UInt32, const CycleInfo *);
} gDriver = {
	NULL, query, add_ref, release, initialize, create_device, destroy_device, client, client, config_change, config_change,
	has_property, is_settable, get_size, get_data, set_data, start_io, stop_io, zero_time, will_do, io_edge, do_io, io_edge,
};

__attribute__((visibility("default"))) void *
SweetAudio_Create(CFAllocatorRef a, CFUUIDRef type)
{
	CFUUIDRef want = CFUUIDGetConstantUUIDWithBytes(NULL, 0x44, 0x3A, 0xBA, 0xB8, 0xE7, 0xB3, 0x49, 0x1A, 0xB9, 0x85, 0xBE,
	    0xB9, 0x18, 0x70, 0x30, 0xDB);
	return type && CFEqual(type, want) ? &gDriverPtr : NULL;
}
