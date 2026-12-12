/*
 * Stage 3: fake-kernel handoff (docs/lavender/STAGE3_PLAN.md).
 * Boot core: copy the embedded fake kernel to PHYS_BASE and verify it, write a
 * minimal ADT and boot_args (Revision 2, Version 2), wake Gold 0x100 at
 * PHYS_BASE with x0 = boot_args PA (PSCI CPU_ON gives XNU's entry contract),
 * then report what the fake kernel recorded (shim/stage3_kernel.S).
 * MMU and caches are off here (ABL hand-off), so plain 8-byte copies suffice.
 */
#include <stdint.h>
#include "console.h"
#include "fdt.h"

#define PHYS_BASE	0xa4000000UL
#define ADT_PA		0xa4010000UL
#define BOOT_ARGS_PA	0xa4020000UL
#define TOP_OF_KDATA	0xa4024000UL
#define MAILBOX_PA	0xa402c000UL
#define REGION_END	0xa4030000UL
#define GOLD_TARGET	0x100UL
#define MB_MAGIC	0x334754534c49414dULL	/* "MAILSTG3" */
#define BOOT_LINE_LENGTH 608

struct boot_video {
	uint64_t v_baseAddr, v_display, v_rowBytes, v_width, v_height, v_depth;
};
struct boot_args {
	uint16_t Revision, Version;
	uint64_t virtBase, physBase, memSize, topOfKernelData;
	struct boot_video Video;
	uint32_t machineType;
	uint64_t deviceTreeP;
	uint32_t deviceTreeLength;
	char CommandLine[BOOT_LINE_LENGTH];
	uint64_t bootFlags, memSizeActual;
};
/* Offsets the fake kernel reads (stage3_kernel.S). */
_Static_assert(__builtin_offsetof(struct boot_args, physBase) == 16, "boot_args layout");
_Static_assert(__builtin_offsetof(struct boot_args, Video) == 40, "boot_args layout");
_Static_assert(__builtin_offsetof(struct boot_args, Video.v_rowBytes) == 56, "boot_args layout");
_Static_assert(__builtin_offsetof(struct boot_args, deviceTreeP) == 96, "boot_args layout");
_Static_assert(__builtin_offsetof(struct boot_args, deviceTreeLength) == 104, "boot_args layout");
_Static_assert(__builtin_offsetof(struct boot_args, CommandLine) == 108, "boot_args layout");
_Static_assert(sizeof(struct boot_args) == 736, "boot_args layout");

struct stage3_mailbox {
	uint64_t magic, x0, current_el, sctlr, daif, mpidr, midr, sp;
	uint64_t revision, version, phys_base, mem_size, top, fb, row_bytes, width, height;
	uint64_t dt_p, dt_len, cmdline4, verdict;
};
_Static_assert(__builtin_offsetof(struct stage3_mailbox, revision) == 64, "mailbox layout");
_Static_assert(__builtin_offsetof(struct stage3_mailbox, verdict) == 160, "mailbox layout");

extern const char stage3_payload[], stage3_payload_end[];
extern int64_t psci_cpu_on(uint64_t target, uint64_t entry, uint64_t context);

static void copy64(uintptr_t dst, uintptr_t src, uint64_t n)
{
	volatile uint64_t *d = (volatile uint64_t *)dst;
	const volatile uint64_t *s = (const volatile uint64_t *)src;
	for (uint64_t i = 0; i < (n + 7) / 8; i++)
		d[i] = s[i];
}

static void zero64(uintptr_t dst, uint64_t n)
{
	volatile uint64_t *d = (volatile uint64_t *)dst;
	for (uint64_t i = 0; i < n / 8; i++)
		d[i] = 0;
}

/* FNV-1a over 64-bit words: copy check only. */
static uint64_t sum64(uintptr_t p, uint64_t n)
{
	const volatile uint64_t *w = (const volatile uint64_t *)p;
	uint64_t h = 0xcbf29ce484222325ULL;
	for (uint64_t i = 0; i < (n + 7) / 8; i++) {
		h ^= w[i];
		h *= 0x100000001b3ULL;
	}
	return h;
}

static uint64_t ticks(void)
{
	uint64_t v;
	__asm__ volatile("isb; mrs %0, cntvct_el0" : "=r"(v));
	return v;
}

/* Minimal Apple device tree: a root node with "name" and "compatible". */
static uint32_t adt_put_prop(uintptr_t at, const char *name, const char *val, uint32_t len)
{
	volatile char *p = (volatile char *)at;
	for (int i = 0; i < 32; i++)
		p[i] = 0;
	for (int i = 0; name[i] && i < 31; i++)
		p[i] = name[i];
	*(volatile uint32_t *)(at + 32) = len;
	for (uint32_t i = 0; i < len; i++)
		p[36 + i] = val[i];
	return 36 + ((len + 3) & ~3U);
}

static uint32_t build_adt(uintptr_t at)
{
	uint32_t off = 8;
	*(volatile uint32_t *)(at + 0) = 2;	/* nProperties */
	*(volatile uint32_t *)(at + 4) = 0;	/* nChildren */
	off += adt_put_prop(at + off, "name", "device-tree", 12);
	off += adt_put_prop(at + off, "compatible", "xiaomi,lavender", 16);
	return off;
}

static void report(volatile struct stage3_mailbox *mb)
{
	/* char array, not pointers: no absolute relocations (image is not relocated) */
	static const char gate[8][24] = {
		"CurrentEL != EL1", "SCTLR M/C/I set", "DAIF != 0x3c0", "MPIDR aff != 0x100",
		"x0 != boot_args", "Rev/Ver != 2/2", "physBase wrong", "v_baseAddr wrong",
	};
	con_hex("X0", mb->x0);
	con_hex("CurrentEL", mb->current_el);
	con_hex("SCTLR_EL1", mb->sctlr);
	con_hex("DAIF", mb->daif);
	con_hex("MPIDR", mb->mpidr);
	con_hex("MIDR", mb->midr);
	con_hex("SP AT ENTRY", mb->sp);
	con_hex2("BA REV/VER", "rev=", mb->revision, "ver=", mb->version);
	con_hex2("BA PHYS/MEM", "phys=", mb->phys_base, "mem=", mb->mem_size);
	con_hex("BA TOP", mb->top);
	con_hex2("BA FB", "base=", mb->fb, "row=", mb->row_bytes);
	con_hex2("BA FB SIZE", "w=", mb->width, "h=", mb->height);
	con_hex2("BA DT", "p=", mb->dt_p, "len=", mb->dt_len);
	con_hex("BA CMDLINE4", mb->cmdline4);
	con_hex("VERDICT BITS", mb->verdict);
	for (int i = 0; i < 8; i++)
		if (mb->verdict & (1ULL << i))
			con_str("FAIL", gate[i]);
}

void stage3_main(uintptr_t dtb)
{
	struct fdt_psci_info psci;
	uint64_t frequency, n, src_sum, dst_sum, adt_len;

	pstore_init();
	con_init(4);
	con_clear(DARK_BG);
	con_str("[STAGE3]", "FAKE KERNEL HANDOFF");
	if (!fdt_is_valid(dtb) || !fdt_get_psci(dtb, &psci) ||
	    psci.method[0] != 's' || psci.method[1] != 'm' ||
	    psci.method[2] != 'c' || psci.method[3]) {
		con_str("ABORT", "PSCI SMC not confirmed");
		goto out;
	}
	{
		uint64_t mpidr;
		__asm__ volatile("mrs %0, mpidr_el1" : "=r"(mpidr));
		con_hex("BOOT CORE MPIDR", mpidr);
	}

	/* 1. payload transfer and integrity */
	n = (uint64_t)(stage3_payload_end - stage3_payload);
	con_hex("PAYLOAD BYTES", n);
	if (n == 0 || n > ADT_PA - PHYS_BASE) {
		con_str("ABORT", "payload size");
		goto out;
	}
	zero64(PHYS_BASE, REGION_END - PHYS_BASE);
	src_sum = sum64((uintptr_t)stage3_payload, n);
	copy64(PHYS_BASE, (uintptr_t)stage3_payload, n);
	dst_sum = sum64(PHYS_BASE, n);
	con_hex2("PAYLOAD SUM", "src=", src_sum, "dst=", dst_sum);
	if (src_sum != dst_sum) {
		con_str("ABORT", "payload copy mismatch");
		goto out;
	}

	/* 2. ADT and boot_args */
	adt_len = build_adt(ADT_PA);
	volatile struct boot_args *ba = (volatile struct boot_args *)BOOT_ARGS_PA;
	ba->Revision = 2;
	ba->Version = 2;
	ba->virtBase = 0;			/* fake kernel runs physical; XNU needs its VA base */
	ba->physBase = PHYS_BASE;
	ba->memSize = 0x100000000UL - PHYS_BASE;	/* rest of DDR bank 1; XNU must exclude carveouts */
	ba->topOfKernelData = TOP_OF_KDATA;
	ba->Video.v_baseAddr = FB_BASE;
	ba->Video.v_display = 1;
	ba->Video.v_rowBytes = FB_STRIDE_4BPP;
	ba->Video.v_width = FB_W;
	ba->Video.v_height = FB_H;
	ba->Video.v_depth = 32;
	ba->deviceTreeP = ADT_PA;		/* PA here; XNU's loader passes a VA */
	ba->deviceTreeLength = (uint32_t)adt_len;
	{
		static const char cmd[] = "stage3";
		for (unsigned i = 0; i < sizeof(cmd); i++)
			ba->CommandLine[i] = cmd[i];
	}
	ba->memSizeActual = ba->memSize;
	con_hex2("ADT", "pa=", ADT_PA, "len=", adt_len);
	con_hex2("BOOT_ARGS", "pa=", BOOT_ARGS_PA, "top=", TOP_OF_KDATA);

	/* 3. handoff to Gold */
	volatile struct stage3_mailbox *mb = (volatile struct stage3_mailbox *)MAILBOX_PA;
	__asm__ volatile("dsb sy; ic iallu; dsb sy; isb" ::: "memory");
	int64_t ret = psci_cpu_on(GOLD_TARGET, PHYS_BASE, BOOT_ARGS_PA);
	con_hex("CPU_ON 0x100", (uint64_t)ret);
	if (ret)
		goto out;
	__asm__ volatile("mrs %0, cntfrq_el0" : "=r"(frequency));
	uint64_t t0 = ticks();
	while (mb->magic != MB_MAGIC && ticks() - t0 < frequency * 3)
		__asm__ volatile("yield");
	if (mb->magic != MB_MAGIC) {
		con_str("ERROR", "fake kernel did not report in 3 s");
		goto out;
	}
	con_hex("REPORT AFTER TICKS", ticks() - t0);
	report(mb);
	con_str("[STAGE3]", mb->verdict ? "HANDOFF CHECKS FAILED" : "HANDOFF CONFIRMED");
out:
	con_str("[STAGE3]", "END");
	con_flush_fb();
}
