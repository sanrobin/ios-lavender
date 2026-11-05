/*
 * Stage 1b Bare-Metal Entry and Gold Core MMU Diagnostic for lavender
 *
 * Provides:
 * 1. Linux arm64 boot header (text_offset 0x80000, magic "ARM\x64", flags 0xa).
 * 2. Primary core setup (VBAR, SP, DAIF mask, BSS clear).
 * 3. Secondary core entry point (secondary_entry):
 *    - Dedicated secondary stack (_sec_stack_top).
 *    - Dedicated secondary exception vectors (sec_vectors, 2 KB aligned).
 *    - Gold core 0x100 MMU 16 KB-granule test.
 *    - Handshake through shared struct (plain stores, PoC flush, sev).
 *    - Zero calls to console, framebuffer, or pstore on secondary core.
 */
	.section .text.head, "ax"
	.globl _head
_head:
	b	_start			/* code0 */
	.long	0			/* code1 */
	.quad	0x80000			/* text_offset = 0x80000 */
	.quad	0x35000			/* image_size = 0x35000 (217,088 bytes, matches _end) */
	.quad	0xa			/* flags: LE, 4K pages, place anywhere */
	.quad	0			/* res2 */
	.quad	0			/* res3 */
	.quad	0			/* res4 */
	.ascii	"ARM\x64"		/* magic at 0x38 */
	.long	0			/* res5 (PE offset) */

	.data
	.balign 16
	.globl stage1b_boot_info
stage1b_boot_info:
	.quad	0	/* entry_pc */
	.quad	0	/* x0 */
	.quad	0	/* x1 */
	.quad	0	/* x2 */
	.quad	0	/* x3 */

	/* Shared handshake struct between primary and Gold core */
	.balign 128
	.globl stage1b_shared
stage1b_shared:
	.quad	0	/* 0x00: stage_marker */
	.quad	0	/* 0x08: current_el */
	.quad	0	/* 0x10: midr */
	.quad	0	/* 0x18: mpidr */
	.quad	0	/* 0x20: sctlr_before */
	.quad	0	/* 0x28: mmfr0 */
	.quad	0	/* 0x30: tgran16 */
	.quad	0	/* 0x38: mair_readback */
	.quad	0	/* 0x40: tcr_readback */
	.quad	0	/* 0x48: ttbr0_readback */
	.quad	0	/* 0x50: sctlr_after_mmu */
	.quad	0	/* 0x58: mmu_test_result (1 = success) */
	.quad	0	/* 0x60: exc_slot */
	.quad	0	/* 0x68: exc_esr */
	.quad	0	/* 0x70: exc_far */
	.quad	0	/* 0x78: exc_elr */

	.text
	.globl get_stage1b_secondary_entry_pa
get_stage1b_secondary_entry_pa:
	adr	x0, secondary_entry
	ret

	.globl get_stage1b_shared_pa
get_stage1b_shared_pa:
	adr	x0, stage1b_shared
	ret

	.globl _start
_start:
	/* 1. Calculate actual runtime physical entry address using PC-relative adr */
	adr	x4, _head
	adr	x5, stage1b_boot_info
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

	/* 6. Enter Stage 1b C diagnostic */
2:	mov	x0, x19
	bl	stage1b_main

	/* 7. Park primary core */
3:	wfe
	b	3b

/*
 * Secondary Core Entry Point (Target for PSCI CPU_ON_64)
 * Register x0 contains context_id = physical pointer to stage1b_shared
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
	b	2f
1:
	msr	vbar_el1, x1
	isb
2:
	/* 4. Call C MMU setup routine with shared struct pointer in x0 */
	mov	x0, x19
	bl	gold_core_mmu_test

	/* If gold_core_mmu_test returns (e.g. on abort), park here */
1:	wfe
	b	1b

/*
 * Gold Core MMU Enable and Permanent Parking Sequence
 * Called from C: gold_mmu_enable_and_park(shared) with x0 = pointer to stage1b_shared.
 * (Under identity mapping, VA == PA).
 *
 * This routine NEVER returns to C. It activates translation, verifies MMU-on
 * execution, writes results into stage1b_shared, cleans to PoC, notifies the
 * primary Silver core via sev, and parks in an infinite WFE loop with the MMU
 * and caches still fully operational.
 */
	.globl gold_mmu_enable_and_park
gold_mmu_enable_and_park:
	/* 1. Invalidate instruction cache before MMU enable */
	ic	iallu
	dsb	sy
	isb

	/* 2. Enable MMU and Caches: M=1 (bit 0), C=1 (bit 2), I=1 (bit 12) -> 0x00c01805 */
	mrs	x1, sctlr_el1
	mov	x2, #((1 << 0) | (1 << 2) | (1 << 12))	/* M=1, C=1, I=1 */
	bic	x1, x1, #(1 << 1)			/* clear A (alignment fault check) */
	bic	x1, x1, #(1 << 19)			/* clear WXN (write-execute-never) */
	orr	x1, x1, x2
	msr	sctlr_el1, x1
	isb

	/* === TRANSLATION ACTIVE: Running under 16 KB Granule Identity MMU === */

	/* 3. Read back active SCTLR_EL1 under MMU-on state */
	mrs	x2, sctlr_el1
	str	x2, [x0, #0x50]		/* shared->sctlr_after_mmu */

	/* 4. Write successful MMU test result (1 = success) */
	mov	x3, #1
	str	x3, [x0, #0x58]		/* shared->mmu_test_result = 1 */

	/* 5. Mark final stage completion: STAGE_1B_DONE */
	ldr	x4, =0x3142444F4E45	/* "1BDONE" */
	str	x4, [x0, #0x00]		/* shared->stage_marker */

	/* 6. Clean shared struct to Point of Coherency (PoC) under active MMU */
	dsb	sy
	dc	civac, x0
	add	x5, x0, #64
	dc	civac, x5
	dsb	sy

	/* 7. Notify primary Silver core waiting in WFE */
	sev

	/* 8. Park permanently in assembly WFE loop with MMU still enabled (NO RETURN TO C) */
gold_mmu_park:
	wfe
	b	gold_mmu_park

/*
 * Dedicated Secondary Core Exception Vectors & Handler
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
	/* Compute stage1b_shared address PC-relatively (independent of x19) */
	adr	x0, stage1b_shared
	str	x18, [x0, #0x60]	/* exc_slot */
	mrs	x1, CurrentEL
	lsr	x1, x1, #2
	cmp	x1, #2
	b.ne	1f
	mrs	x2, esr_el2
	mrs	x3, far_el2
	mrs	x4, elr_el2
	b	2f
1:
	mrs	x2, esr_el1
	mrs	x3, far_el1
	mrs	x4, elr_el1
2:
	str	x2, [x0, #0x68]		/* exc_esr */
	str	x3, [x0, #0x70]		/* exc_far */
	str	x4, [x0, #0x78]		/* exc_elr */
	ldr	x5, =0x5354473145584350	/* "STG1EXCP" */
	str	x5, [x0, #0x00]		/* stage_marker */

	dsb	sy
	dc	civac, x0
	add	x1, x0, #64
	dc	civac, x1
	add	x1, x0, #128
	dc	civac, x1
	dsb	sy
	sev
1:	wfe
	b	1b

/*
 * Primary Exception Vectors
 */
.macro vent slot
	.balign	0x80
	mov	x0, #\slot
	b	exc_dispatch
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

exc_dispatch:
	stp	x29, x30, [sp, #-16]!
	sub	sp, sp, #(30 * 8)
	stp	x0,  x1,  [sp, #0]
	stp	x2,  x3,  [sp, #16]
	stp	x4,  x5,  [sp, #32]
	stp	x6,  x7,  [sp, #48]
	stp	x8,  x9,  [sp, #64]
	stp	x10, x11, [sp, #80]
	stp	x12, x13, [sp, #96]
	stp	x14, x15, [sp, #112]
	stp	x16, x17, [sp, #128]
	stp	x18, x19, [sp, #144]
	stp	x20, x21, [sp, #160]
	stp	x22, x23, [sp, #176]
	stp	x24, x25, [sp, #192]
	stp	x26, x27, [sp, #208]
	str	x28,      [sp, #224]

	mov	x1, sp
	bl	exc_handler

	ldp	x0,  x1,  [sp, #0]
	ldp	x2,  x3,  [sp, #16]
	ldp	x4,  x5,  [sp, #32]
	ldp	x6,  x7,  [sp, #48]
	ldp	x8,  x9,  [sp, #64]
	ldp	x10, x11, [sp, #80]
	ldp	x12, x13, [sp, #96]
	ldp	x14, x15, [sp, #112]
	ldp	x16, x17, [sp, #128]
	ldp	x18, x19, [sp, #144]
	ldp	x20, x21, [sp, #160]
	ldp	x22, x23, [sp, #176]
	ldp	x24, x25, [sp, #192]
	ldp	x26, x27, [sp, #208]
	ldr	x28,      [sp, #224]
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
