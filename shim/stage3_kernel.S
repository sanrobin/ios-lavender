/*
 * Stage 3 fake kernel: runs on Gold 0x100 at PHYS_BASE (0xa4000000), entered by
 * PSCI CPU_ON exactly as XNU would be (EL1, MMU/caches off, x0 = boot_args PA).
 * Records the entry state and boot_args fields into the mailbox, paints a box
 * on the framebuffer taken from boot_args (green = all checks pass, red = not),
 * then parks. Position independent; touches only the mailbox and the box.
 * Mailbox layout is shared with shim/stage3.c (struct stage3_mailbox).
 */
#define MAILBOX		0xa402c000
#define MB_MAGIC	0x334754534c49414d	/* "MAILSTG3" little-endian */

	.text
	.global _kernel_start
_kernel_start:
	mov	x19, x0			/* boot_args PA */
	movz	x20, #(MAILBOX & 0xffff)
	movk	x20, #((MAILBOX >> 16) & 0xffff), lsl #16

	/* +8..+48: entry state */
	str	x19, [x20, #8]
	mrs	x1, CurrentEL
	str	x1, [x20, #16]
	mrs	x1, sctlr_el1
	str	x1, [x20, #24]
	mrs	x1, daif
	str	x1, [x20, #32]
	msr	daifset, #0xf		/* entry DAIF recorded above; now keep everything masked */
	mrs	x1, mpidr_el1
	str	x1, [x20, #40]
	mrs	x1, midr_el1
	str	x1, [x20, #48]
	mov	x1, sp			/* sp is whatever PSCI left; reported, not used */
	str	x1, [x20, #56]

	/* +64..: boot_args fields (layout asserted in stage3.c) */
	ldrh	w1, [x19, #0]		/* Revision */
	str	x1, [x20, #64]
	ldrh	w1, [x19, #2]		/* Version */
	str	x1, [x20, #72]
	ldr	x1, [x19, #16]		/* physBase */
	str	x1, [x20, #80]
	ldr	x1, [x19, #24]		/* memSize */
	str	x1, [x20, #88]
	ldr	x1, [x19, #32]		/* topOfKernelData */
	str	x1, [x20, #96]
	ldr	x21, [x19, #40]		/* Video.v_baseAddr */
	str	x21, [x20, #104]
	ldr	x22, [x19, #56]		/* Video.v_rowBytes */
	str	x22, [x20, #112]
	ldr	x1, [x19, #64]		/* Video.v_width */
	str	x1, [x20, #120]
	ldr	x1, [x19, #72]		/* Video.v_height */
	str	x1, [x20, #128]
	ldr	x1, [x19, #96]		/* deviceTreeP */
	str	x1, [x20, #136]
	ldr	w1, [x19, #104]		/* deviceTreeLength */
	str	x1, [x20, #144]
	ldr	w1, [x19, #108]		/* first 4 bytes of CommandLine */
	str	x1, [x20, #152]

	/* verdict bits (0 = pass): EL1, MMU/C/I off, DAIF all masked, MPIDR aff 0x100,
	 * x0 == 0xa4020000, Rev/Ver 2/2, physBase 0xa4000000, fb 0x9d400000 */
	mov	x23, #0
	ldr	x1, [x20, #16]
	cmp	x1, #4
	cset	x2, ne
	orr	x23, x23, x2
	ldr	x1, [x20, #24]
	mov	x3, #0x1005		/* SCTLR M | C | I */
	tst	x1, x3
	cset	x2, ne
	orr	x23, x23, x2, lsl #1
	ldr	x1, [x20, #32]
	cmp	x1, #0x3c0
	cset	x2, ne
	orr	x23, x23, x2, lsl #2
	ldr	x1, [x20, #40]
	and	x1, x1, #0xffffff
	cmp	x1, #0x100
	cset	x2, ne
	orr	x23, x23, x2, lsl #3
	movz	x3, #0x0000
	movk	x3, #0xa402, lsl #16
	cmp	x19, x3
	cset	x2, ne
	orr	x23, x23, x2, lsl #4
	ldr	x1, [x20, #64]
	ldr	x4, [x20, #72]
	cmp	x1, #2
	ccmp	x4, #2, #0, eq
	cset	x2, ne
	orr	x23, x23, x2, lsl #5
	ldr	x1, [x20, #80]
	movk	x3, #0xa400, lsl #16	/* x3 = 0xa4000000 */
	cmp	x1, x3
	cset	x2, ne
	orr	x23, x23, x2, lsl #6
	movz	x3, #0x0000
	movk	x3, #0x9d40, lsl #16
	cmp	x21, x3
	cset	x2, ne
	orr	x23, x23, x2, lsl #7
	str	x23, [x20, #160]

	/* box: 480 x 360 px at (300, 1700), 4 bytes per pixel, from boot_args fb */
	movz	w5, #0x00ff, lsl #16	/* red   0x00ff0000 */
	movz	w6, #0xff00		/* green 0x0000ff00 */
	cmp	x23, #0
	csel	w5, w6, w5, eq
	cmp	x21, x3			/* only draw if v_baseAddr is the known fb */
	b.ne	2f
	mov	x10, #4320
	cmp	x22, x10
	b.ne	2f
	mov	x7, #1700		/* y */
1:	madd	x8, x7, x22, x21	/* row start */
	add	x8, x8, #(300 * 4)
	mov	x9, #480
3:	str	w5, [x8], #4
	subs	x9, x9, #1
	b.ne	3b
	add	x7, x7, #1
	cmp	x7, #(1700 + 360)
	b.lo	1b
	dsb	sy
2:
	/* publish: magic last */
	movz	x1, #(MB_MAGIC & 0xffff)
	movk	x1, #((MB_MAGIC >> 16) & 0xffff), lsl #16
	movk	x1, #((MB_MAGIC >> 32) & 0xffff), lsl #32
	movk	x1, #((MB_MAGIC >> 48) & 0xffff), lsl #48
	dsb	sy
	str	x1, [x20, #0]
	dsb	sy
	sev
park:
	wfe
	b	park
	.global _kernel_end
_kernel_end:
