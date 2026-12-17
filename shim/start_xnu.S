/* Lavender XNU loader entry: silver boot core from ABL, then gold 0x100 via PSCI. */
.section .text.head,"ax"
.global _head
_head:
	b start
	.long 0
	.quad 0x80000, _end - _head, 0xa
	.quad 0, 0, 0
	.ascii "ARM\x64"
	.long 0
.text
start:
	msr daifset, #0xf
	msr spsel, #1
	adr x1, _stack_top
	mov sp, x1
	mov x19, x0		/* DTB from ABL */
	adr x1, _bss_start
	adr x2, _bss_end
1:	cmp x1, x2
	b.hs 2f
	str xzr, [x1], #8
	b 1b
2:	mov x0, x19
	bl xnu_main
park:
	wfe
	b park

/*
 * Gold 0x100 from PSCI CPU_ON (x0 = context). Stage 3 measured EL1, MMU off,
 * DAIF=0x80: mask everything first. Own stack: the 32K _sec_stacks area.
 */
.global gold_entry
gold_entry:
	msr daifset, #0xf
	msr spsel, #1
	adr x1, _end
	mov sp, x1
	bl gold_main
	b park

/*
 * Silver 1-3 from PSCI CPU_ON (x0 = helper index 1-3): mask, own 8K stack
 * in silver_stacks, then silver_helper_main(x0) (silver_helper.c).
 */
.global silver_entry
silver_entry:
	msr daifset, #0xf
	msr spsel, #1
	adr x1, silver_stacks
	add x2, x0, #1
	lsl x2, x2, #13
	add x1, x1, x2
	mov sp, x1
	bl silver_helper_main
	b park

/*
 * Silver helper exception vectors (VBAR_EL1 set in silver_helper_main): any
 * exception stores ESR/ELR/FAR and the vector offset into the mailbox
 * (SILVERBOX_PA + 0x100 + 0x20 * (MPIDR Aff0 & 3)), once, then parks.
 * Works with the MMU on (identity map) or off.
 */
.macro svec off
	.balign 0x80
	mov x9, #\off
	b silver_fault
.endm
	.balign 0x800
.global silver_vectors
silver_vectors:
	svec 0x000
	svec 0x080
	svec 0x100
	svec 0x180
	svec 0x200
	svec 0x280
	svec 0x300
	svec 0x380
	svec 0x400
	svec 0x480
	svec 0x500
	svec 0x580
	svec 0x600
	svec 0x680
	svec 0x700
	svec 0x780
silver_fault:
	mrs x10, mpidr_el1
	and x10, x10, #3
	lsl x10, x10, #5
	movz x11, #0x8020, lsl #16
	add x11, x11, #0x100
	add x11, x11, x10
	ldr x12, [x11, #24]
	cbnz x12, 2f
	mrs x12, esr_el1
	str x12, [x11]
	mrs x12, elr_el1
	str x12, [x11, #8]
	mrs x12, far_el1
	str x12, [x11, #16]
	orr x9, x9, #0x10000
	str x9, [x11, #24]
	dsb sy
2:	msr daifset, #0xf
3:	wfe
	b 3b

/*
 * Diagnostic SEV pump for gold 0x101 (xnu runs with cpus=1 and never touches
 * it): about every 1 ms (19200 ticks) send SEV, waking any core stuck in WFE.
 * No stack, no memory accesses; runs from loader memory below PHYS_BASE.
 */
.global sev_pump
sev_pump:
	msr daifset, #0xf
	mov x3, #19200
1:	mrs x1, cntvct_el0
	add x1, x1, x3
2:	mrs x2, cntvct_el0
	cmp x2, x1
	b.lo 2b
	sev
	b 1b

/* int64_t psci_cpu_on(uint64_t target, uint64_t entry, uint64_t context) */
.global psci_cpu_on
psci_cpu_on:
	mov x3, x2
	mov x2, x1
	mov x1, x0
	movz x0, #3
	movk x0, #0xc400, lsl #16
	smc #0
	ret

/* int64_t psci_system_reset(void) */
.global psci_system_reset
psci_system_reset:
	movz x0, #9
	movk x0, #0x8400, lsl #16
	mov x1, xzr
	mov x2, xzr
	mov x3, xzr
	smc #0
	ret
