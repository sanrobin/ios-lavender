/*
 * Stage 0c Bare-Metal Boot Shim Entry for Xiaomi Redmi Note 7 (lavender)
 *
 * Conforms to arm64 Linux Image specification:
 *   - Magic "ARM\x64" at offset 0x38
 *   - text_offset 0x80000 (512 KB)
 *   - flags 0xa (LE, 4K page, place anywhere)
 *   - Link-agnostic / PC-relative entry
 */
	.section .text.head, "ax"
	.globl _head
_head:
	b	_start			/* code0 */
	.long	0			/* code1 */
	.quad	0x80000			/* text_offset = 0x80000 */
	.quad	0x1a000			/* image_size = 0x1a000 (106,496 bytes, matches _end) */
	.quad	0xa			/* flags: LE, 4K pages, place anywhere */
	.quad	0			/* res2 */
	.quad	0			/* res3 */
	.quad	0			/* res4 */
	.ascii	"ARM\x64"		/* magic at 0x38 */
	.long	0			/* res5 (PE offset) */

	.data
	.balign 16
	.globl stage0c_boot_info
stage0c_boot_info:
	.quad	0	/* entry_pc */
	.quad	0	/* x0 */
	.quad	0	/* x1 */
	.quad	0	/* x2 */
	.quad	0	/* x3 */

	.text
	.globl _start
_start:
	/* 1. Calculate actual runtime physical entry address using PC-relative adr */
	adr	x4, _head
	adr	x5, stage0c_boot_info
	stp	x4, x0, [x5, #0]	/* entry_pc, x0 */
	stp	x1, x2, [x5, #16]	/* x1, x2 */
	str	x3, [x5, #32]		/* x3 */

	/* Preserve DTB pointer in callee-saved register x19 */
	mov	x19, x0

	/* 2. Mask interrupts */
	msr	daifset, #0xf

	/* 3. Set up stack pointer (SP_ELx for active EL) */
	msr	spsel, #1
	adr	x1, _stack_top
	mov	sp, x1

	/* 4. Set exception vector table for active EL (EL2 or EL1) */
	adr	x1, vectors
	mrs	x2, CurrentEL
	lsr	x2, x2, #2
	cmp	x2, #2
	b.ne	1f
	msr	vbar_el2, x1
	b	2f
1:
	msr	vbar_el1, x1
2:
	isb

	/* 5. Zero .bss */
	adr	x1, _bss_start
	adr	x2, _bss_end
1:	cmp	x1, x2
	b.hs	2f
	str	xzr, [x1], #8
	b	1b

	/* 6. Enter Stage 0c C diagnostic */
2:	mov	x0, x19
	bl	stage0c_main

	/* 7. Park core */
3:	wfe
	b	3b

/*
 * Exception vectors for diagnosing early traps.
 */
.macro vent slot
	.balign	0x80
	stp	x29, x30, [sp, #-16]!
	mov	x29, #\slot
	b	exc_common
.endm

	.balign	0x800
	.globl vectors
vectors:
	vent 0
	vent 1
	vent 2
	vent 3
	vent 4
	vent 5
	vent 6
	vent 7
	vent 8
	vent 9
	vent 10
	vent 11
	vent 12
	vent 13
	vent 14
	vent 15

exc_common:
	sub	sp, sp, #(30 * 8)
	stp	x0, x1, [sp, #0]
	stp	x2, x3, [sp, #16]
	stp	x4, x5, [sp, #32]
	stp	x6, x7, [sp, #48]
	stp	x8, x9, [sp, #64]
	stp	x10, x11, [sp, #80]
	stp	x12, x13, [sp, #96]
	stp	x14, x15, [sp, #112]
	stp	x16, x17, [sp, #128]
	stp	x18, x19, [sp, #144]
	stp	x20, x21, [sp, #160]
	stp	x22, x23, [sp, #176]
	stp	x24, x25, [sp, #192]
	stp	x26, x27, [sp, #208]
	str	x28, [sp, #224]
	mov	x0, x29
	mov	x1, sp
	bl	exc_handler
	ldp	x0, x1, [sp, #0]
	ldp	x2, x3, [sp, #16]
	ldp	x4, x5, [sp, #32]
	ldp	x6, x7, [sp, #48]
	ldp	x8, x9, [sp, #64]
	ldp	x10, x11, [sp, #80]
	ldp	x12, x13, [sp, #96]
	ldp	x14, x15, [sp, #112]
	ldp	x16, x17, [sp, #128]
	ldp	x18, x19, [sp, #144]
	ldp	x20, x21, [sp, #160]
	ldp	x22, x23, [sp, #176]
	ldp	x24, x25, [sp, #192]
	ldp	x26, x27, [sp, #208]
	ldr	x28, [sp, #224]
	add	sp, sp, #(30 * 8)
	ldp	x29, x30, [sp], #16
	eret

	/* Stack inside image reservation */
	.bss
	.balign 16
	.space 0x4000
_stack_top:
