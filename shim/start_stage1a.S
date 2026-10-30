/*
 * Stage 1a Bare-Metal Multi-Core Wakeup Entry for Xiaomi Redmi Note 7 (lavender)
 *
 * Diagnostic Focus:
 * - Sequentially wakes companion Gold cores 0x101, 0x102, 0x103 via PSCI CPU_ON_64 (conduit: smc).
 * - No MMU: Cores execute at EL1 with MMU off.
 * - Each core reads:
 *     MIDR_EL1
 *     MPIDR_EL1
 *     ID_AA64MMFR0_EL1 (TGran16 in bits [23:20])
 *     CurrentEL
 *     SCTLR_EL1
 * - Writes values into shared struct via plain 64-bit aligned stores.
 * - Flushes struct to PoC (dc civac + dsb sy), signals sev, and parks in wfe.
 * - Secondary vectors are 2 KB aligned; secondary core never touches console, FB, or pstore.
 */
	.section .text.head, "ax"
	.globl _head
_head:
	b	_start			/* code0 */
	.long	0			/* code1 */
	.quad	0x80000			/* text_offset = 0x80000 */
	.quad	0x1e000			/* image_size = 0x1e000 (122,880 bytes, matches _end) */
	.quad	0xa			/* flags: LE, 4K pages, place anywhere */
	.quad	0			/* res2 */
	.quad	0			/* res3 */
	.quad	0			/* res4 */
	.ascii	"ARM\x64"		/* magic at 0x38 */
	.long	0			/* res5 (PE offset) */

	.data
	.balign 16
	.globl stage1a_boot_info
stage1a_boot_info:
	.quad	0	/* entry_pc */
	.quad	0	/* x0 */
	.quad	0	/* x1 */
	.quad	0	/* x2 */
	.quad	0	/* x3 */

	/* Shared handshake struct between primary and companion cores */
	.balign 128
	.globl stage1a_shared
stage1a_shared:
	.quad	0	/* 0x00: magic */
	.quad	0	/* 0x08: core101_midr */
	.quad	0	/* 0x10: core101_mpidr */
	.quad	0	/* 0x18: core101_mmfr0 */
	.quad	0	/* 0x20: core101_tgran16 */
	.quad	0	/* 0x28: core101_current_el */
	.quad	0	/* 0x30: core101_sctlr */
	.quad	0	/* 0x38: core101_status */

	.quad	0	/* 0x40: core102_midr */
	.quad	0	/* 0x48: core102_mpidr */
	.quad	0	/* 0x50: core102_mmfr0 */
	.quad	0	/* 0x58: core102_tgran16 */
	.quad	0	/* 0x60: core102_current_el */
	.quad	0	/* 0x68: core102_sctlr */
	.quad	0	/* 0x70: core102_status */

	.quad	0	/* 0x78: core103_midr */
	.quad	0	/* 0x80: core103_mpidr */
	.quad	0	/* 0x88: core103_mmfr0 */
	.quad	0	/* 0x90: core103_tgran16 */
	.quad	0	/* 0x98: core103_current_el */
	.quad	0	/* 0xa0: core103_sctlr */
	.quad	0	/* 0xa8: core103_status */

	.quad	0	/* 0xb0: exc_slot */
	.quad	0	/* 0xb8: exc_esr */
	.quad	0	/* 0xc0: exc_far */
	.quad	0	/* 0xc8: exc_elr */

	.text
	.globl get_stage1a_secondary_entry_pa
get_stage1a_secondary_entry_pa:
	adr	x0, secondary_entry
	ret

	.globl get_stage1a_shared_pa
get_stage1a_shared_pa:
	adr	x0, stage1a_shared
	ret

	.globl _start
_start:
	/* 1. Calculate actual runtime physical entry address using PC-relative adr */
	adr	x4, _head
	adr	x5, stage1a_boot_info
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

	/* 6. Enter Stage 1a C diagnostic */
2:	mov	x0, x19
	bl	stage1a_main

	/* 7. Park primary core */
3:	wfe
	b	3b

/*
 * Secondary Core Entry Point (Target for PSCI CPU_ON_64)
 * Register x0 contains context_id = physical pointer to stage1a_shared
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
	/* 4. Identify core via MPIDR */
	mrs	x4, mpidr_el1
	and	x14, x4, #0xff00	/* Aff1 */
	and	x15, x4, #0xff		/* Aff0 */
	orr	x14, x14, x15		/* Core ID: 0x101, 0x102, 0x103 */

	/* Read identification and feature registers */
	mrs	x3, midr_el1
	mrs	x5, id_aa64mmfr0_el1
	lsr	x6, x5, #20
	and	x6, x6, #0xf		/* tgran16 */
	mrs	x7, CurrentEL
	lsr	x7, x7, #2
	and	x7, x7, #3		/* CurrentEL number */
	mrs	x8, sctlr_el1
	mov	x9, #1			/* status = awake */

	cmp	x14, #0x101
	b.ne	1f
	str	x3, [x19, #0x08]	/* core101_midr */
	str	x4, [x19, #0x10]	/* core101_mpidr */
	str	x5, [x19, #0x18]	/* core101_mmfr0 */
	str	x6, [x19, #0x20]	/* core101_tgran16 */
	str	x7, [x19, #0x28]	/* core101_current_el */
	str	x8, [x19, #0x30]	/* core101_sctlr */
	str	x9, [x19, #0x38]	/* core101_status */
	b	sec_handshake_done

1:	cmp	x14, #0x102
	b.ne	2f
	str	x3, [x19, #0x40]	/* core102_midr */
	str	x4, [x19, #0x48]	/* core102_mpidr */
	str	x5, [x19, #0x50]	/* core102_mmfr0 */
	str	x6, [x19, #0x58]	/* core102_tgran16 */
	str	x7, [x19, #0x60]	/* core102_current_el */
	str	x8, [x19, #0x68]	/* core102_sctlr */
	str	x9, [x19, #0x70]	/* core102_status */
	b	sec_handshake_done

2:	cmp	x14, #0x103
	b.ne	sec_handshake_done
	str	x3, [x19, #0x78]	/* core103_midr */
	str	x4, [x19, #0x80]	/* core103_mpidr */
	str	x5, [x19, #0x88]	/* core103_mmfr0 */
	str	x6, [x19, #0x90]	/* core103_tgran16 */
	str	x7, [x19, #0x98]	/* core103_current_el */
	str	x8, [x19, #0xa0]	/* core103_sctlr */
	str	x9, [x19, #0xa8]	/* core103_status */

sec_handshake_done:
	dsb	sy
	dc	civac, x19
	add	x1, x19, #64
	dc	civac, x1
	add	x1, x19, #128
	dc	civac, x1
	add	x1, x19, #192
	dc	civac, x1
	dsb	sy
	sev
sec_park:
	wfe
	b	sec_park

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
	str	x18, [x19, #0xb0]	/* exc_slot */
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
	str	x2, [x19, #0xb8]	/* exc_esr */
	str	x3, [x19, #0xc0]	/* exc_far */
	str	x4, [x19, #0xc8]	/* exc_elr */
	ldr	x5, =0x5354473145584350	/* "STG1EXCP" */
	str	x5, [x19, #0x00]	/* magic */

	dsb	sy
	dc	civac, x19
	add	x1, x19, #64
	dc	civac, x1
	add	x1, x19, #128
	dc	civac, x1
	add	x1, x19, #192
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
