/*
 * Stage 2a Bare-Metal GICv3 and Architectural Timer Diagnostic for lavender
 *
 * Provides:
 * 1. Linux arm64 boot header (text_offset 0x80000, magic "ARM\x64", flags 0xa).
 * 2. Primary Silver Core 0 setup:
 *    - DAIF masking (0x3C0)
 *    - Stack setup (_stack_top)
 *    - Vector installation (vectors)
 *    - BSS zeroing
 *    - Coordinator entry (stage2a_main)
 * 3. Secondary Gold Core 0x100 setup:
 *    - PSCI CPU_ON_64 target entry (secondary_entry)
 *    - DAIF masking (0x3C0)
 *    - Dedicated secondary stack (_sec_stack_top)
 *    - Dedicated 2 KB-aligned EL1 exception vectors (sec_vectors)
 *    - Fault containment handler (sec_exc_handler):
 *        Records ESR_EL1, FAR_EL1, ELR_EL1 to g_fault_rec and emergency pstore buffer.
 *        Advances ELR_EL1 by 4 to skip faulting instruction.
 *        Executes eret to resume cleanly without hanging.
 * 4. Safe access wrappers:
 *    - mmio_read32_safe, mmio_read64_safe
 *    - safe_read_icc_sre_el1, safe_read_icc_pmr_el1, safe_read_icc_ctlr_el1
 *    - safe_read_cntpct_el0, safe_write_cntp_tval_el0, safe_write_cntp_ctl_el0, safe_read_cntp_ctl_el0
 * 5. MMU enable & test execution under 16 KB virtual memory translation.
 */
	.section .text.head, "ax"
	.globl _head
_head:
	b	_start			/* code0 */
	.long	0			/* code1 */
	.quad	0x80000			/* text_offset = 0x80000 */
	.quad	0x39000			/* image_size = 0x39000 (233,472 bytes, matches _end) */
	.quad	0xa			/* flags: LE, 4K pages, place anywhere */
	.quad	0			/* res2 */
	.quad	0			/* res3 */
	.quad	0			/* res4 */
	.ascii	"ARM\x64"		/* magic at 0x38 */
	.long	0			/* res5 (PE offset) */

	.data
	.balign 16
	.globl stage2a_boot_info
stage2a_boot_info:
	.quad	0	/* entry_pc */
	.quad	0	/* x0 */
	.quad	0	/* x1 */
	.quad	0	/* x2 */
	.quad	0	/* x3 */

	/* Shared diagnostic mailbox between Silver and Gold cores */
	.balign 128
	.globl stage2a_shared
stage2a_shared:
	.space 1024

	/* Fault containment tracking struct */
	.balign 16
	.globl g_fault_rec
g_fault_rec:
	.quad	0	/* 0x00: faulted flag (1 = fault caught) */
	.quad	0	/* 0x08: esr */
	.quad	0	/* 0x10: far */
	.quad	0	/* 0x18: elr */
	.quad	0	/* 0x20: slot */
	.quad	0	/* 0x28: fault_count */

	.text
	.globl get_stage2a_secondary_entry_pa
get_stage2a_secondary_entry_pa:
	adr	x0, secondary_entry
	ret

	.globl get_stage2a_shared_pa
get_stage2a_shared_pa:
	adr	x0, stage2a_shared
	ret

	.globl _start
_start:
	/* 1. Calculate actual runtime physical entry address using PC-relative adr */
	adr	x4, _head
	adr	x5, stage2a_boot_info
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

	/* 4. Set exception vector table for active EL */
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

	/* 6. Enter Stage 2a C coordinator */
2:	mov	x0, x19
	bl	stage2a_main

	/* 7. Park primary core */
3:	wfe
	b	3b

/*
 * Secondary Core Entry Point (Target for PSCI CPU_ON_64)
 * Register x0 contains context_id = physical pointer to stage2a_shared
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
	/* 4. Call C entry routine with shared struct pointer in x0 */
	mov	x0, x19
	bl	gold_core_stage2a_entry

	/* If routine returns, park here */
1:	wfe
	b	1b

/*
 * Enable 16 KB MMU & transition to diagnostic execution
 * Called from C: gold_enable_mmu_and_run(shared)
 */
	.globl gold_enable_mmu_and_run
gold_enable_mmu_and_run:
	/* 1. Invalidate instruction cache */
	ic	iallu
	dsb	sy
	isb

	/* 2. Enable MMU and Caches: M=1, C=1, I=1 -> 0x00c01805 */
	mrs	x1, sctlr_el1
	mov	x2, #((1 << 0) | (1 << 2) | (1 << 12))	/* M=1, C=1, I=1 */
	bic	x1, x1, #(1 << 1)			/* clear A */
	bic	x1, x1, #(1 << 19)			/* clear WXN */
	orr	x1, x1, x2
	msr	sctlr_el1, x1
	isb

	/* === TRANSLATION ACTIVE: Running under 16 KB Granule Identity MMU === */

	/* 3. Call C probe execution routine under active MMU */
	bl	gold_core_stage2a_probes

	/* 4. Clean shared struct to PoC (1024 bytes = 16 lines of 64 bytes) */
	mov	x0, x19
	mov	x1, #0
1:	add	x2, x0, x1
	dc	civac, x2
	add	x1, x1, #64
	cmp	x1, #1024
	b.lo	1b
	dsb	sy

	/* 5. Notify primary Silver core waiting in WFE */
	sev

	/* 6. Park permanently in assembly WFE loop with MMU active */
gold_mmu_park:
	wfe
	b	gold_mmu_park

/*
 * Dedicated Secondary Core Exception Vectors (2 KB aligned)
 */
.macro sec_vent slot
	.balign	0x80
	str	x18, [sp, #-16]!
	mov	x18, #\slot
	b	sec_exc_handler
.endm

	.balign	0x800
	.globl sec_vectors
sec_vectors:
	/* Current EL with SP0 */
	sec_vent 0	/* Synchronous */
	sec_vent 1	/* IRQ */
	sec_vent 2	/* FIQ */
	sec_vent 3	/* SError */

	/* Current EL with SPx (Active regime during probes) */
	sec_vent 4	/* Synchronous EL1h */
	sec_vent 5	/* IRQ EL1h */
	sec_vent 6	/* FIQ EL1h */
	sec_vent 7	/* SError EL1h */

	/* Lower EL using AArch64 */
	sec_vent 8
	sec_vent 9
	sec_vent 10
	sec_vent 11

	/* Lower EL using AArch32 */
	sec_vent 12
	sec_vent 13
	sec_vent 14
	sec_vent 15

/*
 * Fault Containment Exception Handler:
 * 1. Saves registers.
 * 2. Reads ESR, FAR, ELR.
 * 3. Records into g_fault_rec and emergency pstore buffer (0xA01FFF00).
 * 4. Advances ELR by 4 (skips faulting instruction).
 * 5. Restores registers and erets back to caller.
 */
	.globl sec_exc_handler
sec_exc_handler:
	/* Save scratch registers */
	stp	x0, x1, [sp, #-16]!
	stp	x2, x3, [sp, #-16]!
	stp	x4, x5, [sp, #-16]!
	stp	x6, x7, [sp, #-16]!
	stp	x8, lr, [sp, #-16]!

	/* Read exception registers at active EL */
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
	/* Record into g_fault_rec */
	adr	x5, g_fault_rec
	mov	x6, #1
	str	x6, [x5, #0]		/* faulted = 1 */
	str	x2, [x5, #8]		/* esr */
	str	x3, [x5, #16]		/* far */
	str	x4, [x5, #24]		/* elr */
	str	x18, [x5, #32]		/* slot */
	ldr	x6, [x5, #40]		/* fault_count */
	add	x6, x6, #1
	str	x6, [x5, #40]

	/*
	 * Emergency write to pstore fault mailbox at 0xA01FFF00.
	 * Preserves raw fault trace in DRAM even if system hangs later.
	 */
	movz	x7, #0xa01f, lsl #16
	movk	x7, #0xff00, lsl #0	/* 0xa01fff00 */
	ldr	x8, =0x4641554c545f4558	/* "FAULT_EX" */
	str	x8, [x7, #0]
	str	x2, [x7, #8]		/* esr */
	str	x3, [x7, #16]		/* far */
	str	x4, [x7, #24]		/* elr */
	dc	civac, x7
	dsb	sy

	/* Advance ELR by 4 to skip faulting instruction! */
	add	x4, x4, #4
	mrs	x1, CurrentEL
	lsr	x1, x1, #2
	cmp	x1, #2
	b.ne	3f
	msr	elr_el2, x4
	b	4f
3:
	msr	elr_el1, x4
4:
	isb

	/* Restore scratch registers */
	ldp	x8, lr, [sp], #16
	ldp	x6, x7, [sp], #16
	ldp	x4, x5, [sp], #16
	ldp	x2, x3, [sp], #16
	ldp	x0, x1, [sp], #16
	ldr	x18, [sp], #16

	eret

/*
 * =========================================================================
 * Safe Access Wrappers (Fault Contained)
 * =========================================================================
 */

/*
 * uint32_t mmio_read32_safe(uintptr_t addr, uint32_t *val_out, uint64_t *esr_out, uint64_t *far_out)
 * Returns: 0 on OK, 1 on FAULT
 */
	.globl mmio_read32_safe
mmio_read32_safe:
	adr	x4, g_fault_rec
	str	xzr, [x4, #0]		/* clear faulted */
	dsb	sy
	isb
	ldr	w5, [x0]		/* MMIO read (may fault) */
	isb
	ldr	x6, [x4, #0]
	cbnz	x6, 1f
	str	w5, [x1]
	mov	w0, #0
	ret
1:
	ldr	x7, [x4, #8]		/* esr */
	str	x7, [x2]
	ldr	x8, [x4, #16]		/* far */
	str	x8, [x3]
	mov	w0, #1
	ret

/*
 * uint32_t mmio_read64_safe(uintptr_t addr, uint64_t *val_out, uint64_t *esr_out, uint64_t *far_out)
 * Returns: 0 on OK, 1 on FAULT
 */
	.globl mmio_read64_safe
mmio_read64_safe:
	adr	x4, g_fault_rec
	str	xzr, [x4, #0]
	dsb	sy
	isb
	ldr	x5, [x0]		/* 64-bit MMIO read (may fault) */
	isb
	ldr	x6, [x4, #0]
	cbnz	x6, 1f
	str	x5, [x1]
	mov	w0, #0
	ret
1:
	ldr	x7, [x4, #8]
	str	x7, [x2]
	ldr	x8, [x4, #16]
	str	x8, [x3]
	mov	w0, #1
	ret

/*
 * Safe readers for GIC CPU Interface system registers
 */
	.globl safe_read_icc_sre_el1
safe_read_icc_sre_el1:
	adr	x4, g_fault_rec
	str	xzr, [x4, #0]
	dsb	sy
	isb
	mrs	x5, s3_0_c12_c12_5	/* ICC_SRE_EL1 */
	isb
	ldr	x6, [x4, #0]
	cbnz	x6, 1f
	str	x5, [x0]
	mov	w0, #0
	ret
1:
	ldr	x7, [x4, #8]
	str	x7, [x1]
	ldr	x8, [x4, #16]
	str	x8, [x2]
	mov	w0, #1
	ret

	.globl safe_read_icc_pmr_el1
safe_read_icc_pmr_el1:
	adr	x4, g_fault_rec
	str	xzr, [x4, #0]
	dsb	sy
	isb
	mrs	x5, s3_0_c4_c6_0	/* ICC_PMR_EL1 */
	isb
	ldr	x6, [x4, #0]
	cbnz	x6, 1f
	str	x5, [x0]
	mov	w0, #0
	ret
1:
	ldr	x7, [x4, #8]
	str	x7, [x1]
	ldr	x8, [x4, #16]
	str	x8, [x2]
	mov	w0, #1
	ret

	.globl safe_read_icc_ctlr_el1
safe_read_icc_ctlr_el1:
	adr	x4, g_fault_rec
	str	xzr, [x4, #0]
	dsb	sy
	isb
	mrs	x5, s3_0_c12_c12_4	/* ICC_CTLR_EL1 */
	isb
	ldr	x6, [x4, #0]
	cbnz	x6, 1f
	str	x5, [x0]
	mov	w0, #0
	ret
1:
	ldr	x7, [x4, #8]
	str	x7, [x1]
	ldr	x8, [x4, #16]
	str	x8, [x2]
	mov	w0, #1
	ret

/*
 * Safe readers/writers for Physical Timer (CNTP)
 */
	.globl safe_read_cntpct_el0
safe_read_cntpct_el0:
	adr	x4, g_fault_rec
	str	xzr, [x4, #0]
	dsb	sy
	isb
	mrs	x5, cntpct_el0
	isb
	ldr	x6, [x4, #0]
	cbnz	x6, 1f
	str	x5, [x0]
	mov	w0, #0
	ret
1:
	ldr	x7, [x4, #8]
	str	x7, [x1]
	ldr	x8, [x4, #16]
	str	x8, [x2]
	mov	w0, #1
	ret

	.globl safe_write_cntp_tval_el0
safe_write_cntp_tval_el0:
	adr	x4, g_fault_rec
	str	xzr, [x4, #0]
	dsb	sy
	isb
	msr	cntp_tval_el0, x0
	isb
	ldr	x6, [x4, #0]
	cbnz	x6, 1f
	mov	w0, #0
	ret
1:
	ldr	x7, [x4, #8]
	str	x7, [x1]
	ldr	x8, [x4, #16]
	str	x8, [x2]
	mov	w0, #1
	ret

	.globl safe_write_cntp_ctl_el0
safe_write_cntp_ctl_el0:
	adr	x4, g_fault_rec
	str	xzr, [x4, #0]
	dsb	sy
	isb
	msr	cntp_ctl_el0, x0
	isb
	ldr	x6, [x4, #0]
	cbnz	x6, 1f
	mov	w0, #0
	ret
1:
	ldr	x7, [x4, #8]
	str	x7, [x1]
	ldr	x8, [x4, #16]
	str	x8, [x2]
	mov	w0, #1
	ret

	.globl safe_read_cntp_ctl_el0
safe_read_cntp_ctl_el0:
	adr	x4, g_fault_rec
	str	xzr, [x4, #0]
	dsb	sy
	isb
	mrs	x5, cntp_ctl_el0
	isb
	ldr	x6, [x4, #0]
	cbnz	x6, 1f
	str	w5, [x0]
	mov	w0, #0
	ret
1:
	ldr	x7, [x4, #8]
	str	x7, [x1]
	ldr	x8, [x4, #16]
	str	x8, [x2]
	mov	w0, #1
	ret

/*
 * Primary Core Exception Vectors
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
