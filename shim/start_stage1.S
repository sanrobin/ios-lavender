/*
 * Stage 1 Bare-Metal Entry and Gold Core MMU Test for lavender
 *
 * Provides:
 * 1. Linux arm64 boot header (text_offset 0x80000, magic "ARM\x64", flags 0xa).
 * 2. Primary core setup (VBAR, SP, DAIF mask, BSS clear).
 * 3. Secondary core entry point (secondary_entry):
 *    - Independent stack (_sec_stack_top).
 *    - Dedicated secondary exception vectors (sec_vectors, 2 KB aligned).
 *    - Gold core 0x100 MMU 16 KB-granule test.
 *    - Gold cores 0x101..0x103 register query.
 *    - Handshake through shared struct (plain stores, PoC flush, sev).
 *    - Zero calls to console, framebuffer, or pstore on secondary cores.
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
	.globl stage1_boot_info
stage1_boot_info:
	.quad	0	/* entry_pc */
	.quad	0	/* x0 */
	.quad	0	/* x1 */
	.quad	0	/* x2 */
	.quad	0	/* x3 */

	/* Shared handshake struct between primary and secondary cores */
	.balign 128
	.globl stage1_shared
stage1_shared:
	.quad	0	/* 0x00: magic (0x53544731474C4430 "STG1GLD0", 0x535447314D4D5531 "STG1MMU1", 0x53544731444F4E45 "STG1DONE") */
	.quad	0	/* 0x08: current_el */
	.quad	0	/* 0x10: midr */
	.quad	0	/* 0x18: mpidr */
	.quad	0	/* 0x20: sctlr_before */
	.quad	0	/* 0x28: mmfr0 */
	.quad	0	/* 0x30: sctlr_after_mmu */
	.quad	0	/* 0x38: mmu_test_result (1 = success) */
	.quad	0	/* 0x40: core101_midr */
	.quad	0	/* 0x48: core101_mmfr0 */
	.quad	0	/* 0x50: core101_status (1 = awake) */
	.quad	0	/* 0x58: core102_midr */
	.quad	0	/* 0x60: core102_mmfr0 */
	.quad	0	/* 0x68: core102_status (1 = awake) */
	.quad	0	/* 0x70: core103_midr */
	.quad	0	/* 0x78: core103_mmfr0 */
	.quad	0	/* 0x80: core103_status (1 = awake) */
	.quad	0	/* 0x88: exc_slot */
	.quad	0	/* 0x90: exc_esr */
	.quad	0	/* 0x98: exc_far */
	.quad	0	/* 0xa0: exc_elr */
	.quad	0	/* 0xa8: reserved */

	.text
	.globl get_stage1_secondary_entry_pa
get_stage1_secondary_entry_pa:
	adr	x0, secondary_entry
	ret

	.globl get_stage1_shared_pa
get_stage1_shared_pa:
	adr	x0, stage1_shared
	ret

	.globl _start
_start:
	/* 1. Calculate actual runtime physical entry address using PC-relative adr */
	adr	x4, _head
	adr	x5, stage1_boot_info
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

	/* 6. Enter Stage 1 C diagnostic */
2:	mov	x0, x19
	bl	stage1_main

	/* 7. Park primary core */
3:	wfe
	b	3b

/*
 * Secondary Core Entry Point (Target for PSCI CPU_ON_64)
 * Register x0 contains context_id = physical pointer to stage1_shared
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

	/* 4. Read MPIDR to identify which secondary core woke up */
	mrs	x4, mpidr_el1
	and	x14, x4, #0xff00	/* Aff1 */
	and	x15, x4, #0xff		/* Aff0 */
	orr	x14, x14, x15		/* Core ID: 0x100, 0x101, 0x102, 0x103 */

	/* Check if this is Core 0x100 (MMU test core) */
	cmp	x14, #0x100
	b.eq	gold_0x100_entry

	/* Otherwise: Secondary cluster companion core (0x101, 0x102, or 0x103) */
	mrs	x3, midr_el1
	mrs	x6, id_aa64mmfr0_el1

	cmp	x14, #0x101
	b.ne	1f
	str	x3, [x19, #0x40]	/* core101_midr */
	str	x6, [x19, #0x48]	/* core101_mmfr0 */
	mov	x7, #1
	str	x7, [x19, #0x50]	/* core101_status */
	b	sec_handshake_done

1:	cmp	x14, #0x102
	b.ne	2f
	str	x3, [x19, #0x58]	/* core102_midr */
	str	x6, [x19, #0x60]	/* core102_mmfr0 */
	mov	x7, #1
	str	x7, [x19, #0x68]	/* core102_status */
	b	sec_handshake_done

2:	cmp	x14, #0x103
	b.ne	sec_handshake_done
	str	x3, [x19, #0x70]	/* core103_midr */
	str	x6, [x19, #0x78]	/* core103_mmfr0 */
	mov	x7, #1
	str	x7, [x19, #0x80]	/* core103_status */
	b	sec_handshake_done

sec_handshake_done:
	dsb	sy
	dc	civac, x19
	add	x1, x19, #64
	dc	civac, x1
	add	x1, x19, #128
	dc	civac, x1
	dsb	sy
	sev
sec_park:
	wfe
	b	sec_park

gold_0x100_entry:
	/* Call C MMU test routine with shared struct pointer in x0 */
	mov	x0, x19
	bl	gold_core_mmu_test

	/* Clean shared struct to PoC */
	dsb	sy
	dc	civac, x19
	add	x1, x19, #64
	dc	civac, x1
	add	x1, x19, #128
	dc	civac, x1
	dsb	sy
	sev
gold_park:
	wfe
	b	gold_park

/*
 * Dedicated Secondary Core Exception Vectors & Handler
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
	adr	x19, stage1_shared
	str	x18, [x19, #0x88]	/* exc_slot */

	mrs	x16, CurrentEL
	lsr	x16, x16, #2
	cmp	x16, #2
	b.ne	1f
	mrs	x17, esr_el2
	str	x17, [x19, #0x90]	/* exc_esr */
	mrs	x17, far_el2
	str	x17, [x19, #0x98]	/* exc_far */
	mrs	x17, elr_el2
	str	x17, [x19, #0xa0]	/* exc_elr */
	b	2f
1:
	mrs	x17, esr_el1
	str	x17, [x19, #0x90]	/* exc_esr */
	mrs	x17, far_el1
	str	x17, [x19, #0x98]	/* exc_far */
	mrs	x17, elr_el1
	str	x17, [x19, #0xa0]	/* exc_elr */
2:
	dsb	sy

	/* Magic marker indicating secondary exception: STG1EXC (0x5354473142455843) */
	ldr	x17, =0x5354473142455843
	str	x17, [x19, #0x00]

	/* Clean shared struct to Point of Coherency (PoC) */
	dc	civac, x19
	add	x17, x19, #64
	dc	civac, x17
	add	x17, x19, #128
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
