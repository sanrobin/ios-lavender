/*
 * Stage 0b Bare-Metal Entry and Secondary Core Bringup for lavender
 *
 * Provides:
 * 1. Linux arm64 boot header (text_offset 0x80000, magic "ARM\x64", flags 0xa).
 * 2. Primary core setup (VBAR, SP, DAIF mask, BSS clear).
 * 3. Secondary core entry point (secondary_entry) called via PSCI CPU_ON_64:
 *    - Independent stack (_sec_stack_top).
 *    - VBAR setup for current EL (EL1 or EL2).
 *    - Register capture into shared struct (aligned plain stores only).
 *    - Cache maintenance to PoC (dc civac + dsb sy).
 *    - Event signal (sev) and low-power wait (wfe).
 * 4. Exception vector table.
 */
	.section .text.head, "ax"
	.globl _head
_head:
	b	_start			/* code0 */
	.long	0			/* code1 */
	.quad	0x80000			/* text_offset = 0x80000 */
	.quad	0x1f000			/* image_size = 0x1f000 (126,976 bytes, matches _end) */
	.quad	0xa			/* flags: LE, 4K pages, place anywhere */
	.quad	0			/* res2 */
	.quad	0			/* res3 */
	.quad	0			/* res4 */
	.ascii	"ARM\x64"		/* magic at 0x38 */
	.long	0			/* res5 (PE offset) */

	.data
	.balign 16
	.globl stage0b_boot_info
stage0b_boot_info:
	.quad	0	/* entry_pc */
	.quad	0	/* x0 */
	.quad	0	/* x1 */
	.quad	0	/* x2 */
	.quad	0	/* x3 */

	/* Shared handshake struct between primary and secondary core */
	.balign 128
	.globl stage0b_shared
stage0b_shared:
	.quad	0	/* 0x00: magic (0x5354473042474c44 "STG0BGLD" or 0x5354473042455843 "STG0BEXC") */
	.quad	0	/* 0x08: current_el */
	.quad	0	/* 0x10: midr */
	.quad	0	/* 0x18: mpidr */
	.quad	0	/* 0x20: sctlr */
	.quad	0	/* 0x28: mmfr0 */
	.quad	0	/* 0x30: mmfr1 */
	.quad	0	/* 0x38: mmfr2 */
	.quad	0	/* 0x40: isar0 */
	.quad	0	/* 0x48: isar1 */
	.quad	0	/* 0x50: daif */
	.quad	0	/* 0x58: cntvct */
	.quad	0	/* 0x60: exc_slot */
	.quad	0	/* 0x68: exc_esr */
	.quad	0	/* 0x70: exc_far */
	.quad	0	/* 0x78: exc_elr */

	.text
	.globl get_secondary_entry_pa
get_secondary_entry_pa:
	adr	x0, secondary_entry
	ret

	.globl get_shared_struct_pa
get_shared_struct_pa:
	adr	x0, stage0b_shared
	ret

	.globl _start
_start:
	/* 1. Calculate actual runtime physical entry address using PC-relative adr */
	adr	x4, _head
	adr	x5, stage0b_boot_info
	stp	x4, x0, [x5, #0]	/* entry_pc, x0 */
	stp	x1, x2, [x5, #16]	/* x1, x2 */
	str	x3, [x5, #32]		/* x3 */

	/* Preserve DTB pointer in callee-saved register x19 */
	mov	x19, x0

	/* 2. Mask interrupts */
	msr	daifset, #0xf

	/* 3. Set up primary core stack pointer */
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

	/* 6. Enter Stage 0b C diagnostic */
2:	mov	x0, x19
	bl	stage0b_main

	/* 7. Park core */
3:	wfe
	b	3b

/*
 * Secondary Core Entry Point (Target for PSCI CPU_ON_64)
 * Register x0 contains context_id = physical pointer to stage0b_shared
 */
	.globl secondary_entry
	.balign 64
secondary_entry:
	/* 1. Mask interrupts immediately */
	msr	daifset, #0xf

	/* 2. Set up dedicated secondary stack pointer */
	msr	spsel, #1
	adr	x1, _sec_stack_top
	mov	sp, x1

	/* Preserve shared struct physical pointer in x19 */
	mov	x19, x0

	/* 3. Install dedicated secondary exception vectors at active EL */
	adr	x1, sec_vectors
	mrs	x2, CurrentEL
	lsr	x2, x2, #2
	cmp	x2, #2
	b.ne	1f
	msr	vbar_el2, x1
	isb
	mrs	x5, sctlr_el2
	b	2f
1:
	msr	vbar_el1, x1
	isb
	mrs	x5, sctlr_el1
2:

	/* 4. Read architectural registers on Gold core */
	mrs	x3, midr_el1
	mrs	x4, mpidr_el1
	mrs	x6, id_aa64mmfr0_el1
	mrs	x7, id_aa64mmfr1_el1
	mrs	x8, id_aa64mmfr2_el1
	mrs	x9, id_aa64isar0_el1
	mrs	x10, id_aa64isar1_el1
	mrs	x11, daif
	mrs	x12, cntvct_el0

	/* 5. Write to shared struct using aligned plain stores only (Device memory) */
	str	x2, [x19, #8]		/* current_el */
	str	x3, [x19, #16]		/* midr */
	str	x4, [x19, #24]		/* mpidr */
	str	x5, [x19, #32]		/* sctlr */
	str	x6, [x19, #40]		/* mmfr0 */
	str	x7, [x19, #48]		/* mmfr1 */
	str	x8, [x19, #56]		/* mmfr2 */
	str	x9, [x19, #64]		/* isar0 */
	str	x10, [x19, #72]		/* isar1 */
	str	x11, [x19, #80]		/* daif */
	str	x12, [x19, #88]		/* cntvct */

	/* Ensure all payload stores complete before setting magic marker */
	dsb	sy

	/* Write magic marker: 0x5354473042474c44 ("STG0BGLD") */
	ldr	x1, =0x5354473042474c44
	str	x1, [x19, #0]

	/* 6. Clean shared struct (128 bytes) to Point of Coherency (PoC) */
	dc	civac, x19
	add	x1, x19, #64
	dc	civac, x1
	dsb	sy

	/* 7. Send event to wake primary core from wfe */
	sev

	/* 8. Park secondary core safely */
sec_park:
	wfe
	b	sec_park

/*
 * Dedicated Secondary Core Exception Vectors & Handler
 *
 * Secondary core exception vectors write ESR/FAR/ELR and vector slot into
 * the shared handshake struct and park in a wfe loop.
 *
 * CRITICAL RULE: Absolutely NO calls to console, framebuffer, or pstore.
 */
.macro sec_vent slot
	.balign	0x80
	mov	x18, #\slot
	b	sec_exc_handler
.endm

	.balign	0x800
	.globl sec_vectors
sec_vectors:
	sec_vent 0
	sec_vent 1
	sec_vent 2
	sec_vent 3
	sec_vent 4
	sec_vent 5
	sec_vent 6
	sec_vent 7
	sec_vent 8
	sec_vent 9
	sec_vent 10
	sec_vent 11
	sec_vent 12
	sec_vent 13
	sec_vent 14
	sec_vent 15

	.globl sec_exc_handler
sec_exc_handler:
	/* Locate shared struct PA using PC-relative adr */
	adr	x19, stage0b_shared
	str	x18, [x19, #0x60]	/* exc_slot */

	mrs	x16, CurrentEL
	lsr	x16, x16, #2
	cmp	x16, #2
	b.ne	1f
	mrs	x17, esr_el2
	str	x17, [x19, #0x68]	/* exc_esr */
	mrs	x17, far_el2
	str	x17, [x19, #0x70]	/* exc_far */
	mrs	x17, elr_el2
	str	x17, [x19, #0x78]	/* exc_elr */
	b	2f
1:
	mrs	x17, esr_el1
	str	x17, [x19, #0x68]	/* exc_esr */
	mrs	x17, far_el1
	str	x17, [x19, #0x70]	/* exc_far */
	mrs	x17, elr_el1
	str	x17, [x19, #0x78]	/* exc_elr */
2:
	dsb	sy

	/* Magic marker indicating secondary exception: STG0BEXC (0x5354473042455843) */
	ldr	x17, =0x5354473042455843
	str	x17, [x19, #0x00]

	/* Clean shared struct (128 bytes) to Point of Coherency (PoC) */
	dc	civac, x19
	add	x17, x19, #64
	dc	civac, x17
	dsb	sy

	/* Signal primary core */
	sev

sec_exc_park:
	wfe
	b	sec_exc_park

/*
 * Primary core exception vectors for diagnosing unexpected traps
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

	/* Stacks inside image reservation */
	.bss
	.balign 16
	.space 0x4000
_stack_top:

	.space 0x4000
_sec_stack_top:
