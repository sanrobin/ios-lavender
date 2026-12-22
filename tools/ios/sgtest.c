/*
 * sgtest: the sgpu library (tools/ios/sgpu.c) on the phone, step by step,
 * each step only if the one before it finished:
 *   1. cs_fill, 4 workgroups of 64, through sg_dispatch (gputest's proven state)
 *   2. two dispatches in one command buffer, to two buffers, a barrier between
 *   3. 50 command buffers one after the other: the cost of a submit and a wait
 *   4. cs_copy: the first ldg (a load from a buffer), out[i] = in[i] + c
 *   5. the buffers closed again (GEM_CLOSE)
 * Like gputest it waits for /private/var/sweet-go-compute first, so that the
 * PC records the live log (the card log stops flushing once the GPU opens).
 * Started by launchd as /private/var/sweet-gputest (tools/ios/add-launchd-job.py).
 */
#include "sgpu.h"
#include "cs_fill.h"
#include "cs_copy.h"

extern int snprintf(char *, size_t, const char *, ...);
extern int usleep(unsigned int);
extern int access(const char *, int);
extern int unlink(const char *);

#define K 0x9e3779b1u
#define CANARY 0xdeadbeefu
#define GO "/private/var/sweet-go-compute"

static struct sg_device dev;
static char t[120];

static void
say(void)
{
	sg_log(&dev, t);
}

/* how many of the first n words are i*K + v, and how many of the rest of 1024 are the canary */
static void
check(const struct sg_buffer *b, uint32_t n, uint32_t v, uint32_t *good, uint32_t *kept)
{
	*good = *kept = 0;
	for (uint32_t i = 0; i < 1024; i++) {
		if (i < n) {
			*good += b->cpu[i] == i * K + v;
		} else {
			*kept += b->cpu[i] == CANARY;
		}
	}
}

static void
canary(struct sg_buffer *b)
{
	for (uint32_t i = 0; i < 1024; i++) {
		b->cpu[i] = CANARY;
	}
}

static int
fill(struct sg_cmdbuf *cb, const struct sg_kernel *k, const struct sg_buffer *out, uint32_t v, uint32_t groups)
{
	const uint32_t c[8] = { v, 0, 0, 0, (uint32_t)out->gpu, (uint32_t)(out->gpu >> 32), 0, 0 };
	const uint32_t g[3] = { groups, 1, 1 }, l[3] = { 64, 1, 1 };
	sg_use(cb, out, SG_WRITE);
	sg_dispatch(cb, k, c, 2, g, l);
	return cb->err;
}

static int
run(struct sg_cmdbuf *cb, const char *what, uint64_t *us)
{
	uint64_t t0 = sg_now_ns();
	int r = sg_commit(cb);
	if (r) {
		snprintf(t, sizeof(t), "%s: commit %#x (err %d)", what, r, cb->err);
		say();
		return -1;
	}
	r = sg_wait(cb, 1000000000ull);         /* 1 s: below the kernel's 2 s hang mark */
	*us = (sg_now_ns() - t0) / 1000;
	if (r) {
		snprintf(t, sizeof(t), "%s: wait %#x after %llu us, fence %u, end marker %u", what, r,
		    (unsigned long long)*us, cb->fence, sg_end_marker(cb));
		say();
		return -1;
	}
	return 0;
}

int
main(void)
{
	struct sg_buffer a, b, c;
	struct sg_kernel kfill, kcopy;
	struct sg_cmdbuf cb;
	uint32_t good, kept, good2, kept2;
	uint64_t us;
	int r = sg_open(&dev);
	if (r) {
		snprintf(t, sizeof(t), "open: %#x", r);
		say();
		return 1;
	}
	/* launchd may start this before the kernel has the GPU running: kIOReturnNotReady until then */
	for (int i = 0; i < 300 && (r = sg_buffer_new(&dev, &a, 4096)) == (int)0xe00002d8; i++) {
		usleep(1000000);
	}
	if (r || (r = sg_buffer_new(&dev, &b, 4096)) || (r = sg_buffer_new(&dev, &c, 4096)) ||
	    (r = sg_kernel_new(&dev, &kfill, cs_fill, CS_FILL_UNITS, 5)) ||
	    (r = sg_kernel_new(&dev, &kcopy, cs_copy, CS_COPY_UNITS, 6)) ||
	    (r = sg_cmdbuf_new(&dev, &cb, 16384))) {
		snprintf(t, sizeof(t), "setup: %#x", r);
		say();
		return 1;
	}
	snprintf(t, sizeof(t), "chip %#llx; buffers %#llx %#llx %#llx; waiting for " GO,
	    (unsigned long long)dev.chip, (unsigned long long)a.gpu, (unsigned long long)b.gpu, (unsigned long long)c.gpu);
	say();
	int go = 0;
	for (int i = 0; i < 1800 && !(go = access(GO, 0) == 0); i++) {
		usleep(1000000);
	}
	if (!go) {
		snprintf(t, sizeof(t), "no go file");
		say();
		return 0;
	}
	unlink(GO);
	usleep(2000000);

	/* 1 */
	canary(&a);
	sg_cmdbuf_reset(&cb);
	if (fill(&cb, &kfill, &a, 0x1111, 4) || run(&cb, "step 1", &us)) {
		return 1;
	}
	check(&a, 256, 0x1111, &good, &kept);
	snprintf(t, sizeof(t), "step 1 (fill 4x64): %u of 256 right, %u of 768 canary, %llu us, %u words",
	    good, kept, (unsigned long long)us, cb.n);
	say();
	if (good != 256 || kept != 768) {
		return 1;
	}

	/* 2 */
	canary(&a);
	canary(&b);
	sg_cmdbuf_reset(&cb);
	fill(&cb, &kfill, &a, 0x2222, 2);
	sg_barrier(&cb);
	if (fill(&cb, &kfill, &b, 0x3333, 4) || run(&cb, "step 2", &us)) {
		return 1;
	}
	check(&a, 128, 0x2222, &good, &kept);
	check(&b, 256, 0x3333, &good2, &kept2);
	snprintf(t, sizeof(t), "step 2 (2 dispatches): a %u/128 %u/896, b %u/256 %u/768, %llu us",
	    good, kept, good2, kept2, (unsigned long long)us);
	say();
	if (good != 128 || kept != 896 || good2 != 256 || kept2 != 768) {
		return 1;
	}

	/* 3 */
	uint64_t t0 = sg_now_ns(), worst = 0;
	uint32_t bad = 0;
	for (uint32_t i = 0; i < 50; i++) {
		sg_cmdbuf_reset(&cb);
		if (fill(&cb, &kfill, &a, 0x4000 + i, 4) || run(&cb, "step 3", &us)) {
			return 1;
		}
		worst = us > worst ? us : worst;
		check(&a, 256, 0x4000 + i, &good, &kept);
		bad += good != 256;
	}
	snprintf(t, sizeof(t), "step 3 (50 command buffers): %llu us each on average, worst %llu, %u wrong",
	    (unsigned long long)((sg_now_ns() - t0) / 50000), (unsigned long long)worst, bad);
	say();
	if (bad) {
		return 1;
	}

	/* 4: a holds 0x4031's fill (the last of step 3) */
	canary(&c);
	const uint32_t k4[8] = { 0x55, 0, 0, 0, (uint32_t)c.gpu, (uint32_t)(c.gpu >> 32), (uint32_t)a.gpu, (uint32_t)(a.gpu >> 32) };
	const uint32_t g[3] = { 4, 1, 1 }, l[3] = { 64, 1, 1 };
	sg_cmdbuf_reset(&cb);
	sg_use(&cb, &a, SG_READ);
	sg_use(&cb, &c, SG_WRITE);
	sg_dispatch(&cb, &kcopy, k4, 2, g, l);
	if (run(&cb, "step 4", &us)) {
		return 1;
	}
	good = kept = 0;
	for (uint32_t i = 0; i < 1024; i++) {
		if (i < 256) {
			good += c.cpu[i] == i * K + 0x4031 + 0x55;
		} else {
			kept += c.cpu[i] == CANARY;
		}
	}
	snprintf(t, sizeof(t), "step 4 (ldg copy): %u of 256 right, %u of 768 canary, [0] %08x [1] %08x, %llu us%s",
	    good, kept, c.cpu[0], c.cpu[1], (unsigned long long)us, good == 256 && kept == 768 ? ": LOADS WORK" : "");
	say();

	/* 5 */
	sg_buffer_free(&dev, &c);
	sg_buffer_free(&dev, &b);
	sg_buffer_free(&dev, &a);
	sg_kernel_free(&dev, &kcopy);
	sg_kernel_free(&dev, &kfill);
	sg_cmdbuf_free(&cb);
	snprintf(t, sizeof(t), "step 5: closed; sgtest done");
	say();
	sg_close(&dev);
	return 0;
}
