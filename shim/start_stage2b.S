/* Stackless EL1 secondary. x0 is the dedicated slot supplied to PSCI CPU_ON. */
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
	adr x1, _bss_start
	adr x2, _bss_end
1:	cmp x1, x2
	b.hs 2f
	str xzr, [x1], #8
	b 1b
2:	bl stage2b_main
park:
	wfe
	b park

/* C arguments: target affinity and slot. */
.global start_gold
start_gold:
	mov x3, x1
	mov x1, x0
	adr x2, gold
	movz x0, #3
	movk x0, #0xc400, lsl #16
	smc #0
	ret

gold:
	msr daifset, #0xf
	mrs x1, CurrentEL
	cmp x1, #4
	b.ne park
	msr spsel, #1
	adr x1, vectors
	msr vbar_el1, x1
	isb
	mov x2, #0	/* bit mask of trapped reads */
	mov x3, #1	/* bit for current read */
	add x4, x0, #16
.macro probe reg
	adr x5, 1f
1:	mrs x6, \reg
	str x6, [x4], #8
	lsl x3, x3, #1
.endm
#define REG(label, operand) probe operand
#include "stage2b_regs.def"
#undef REG
	str x2, [x0, #8]
	dsb sy
	mov x1, #1
	str x1, [x0]
	dsb sy
	sev
	b park

/* Only advance an EL1h synchronous exception at the exact active probe PC. */
.balign 2048
vectors:
.rept 4
	b park
	.balign 128
.endr
	b probe_fault
	.balign 128
.rept 11
	b park
	.balign 128
.endr
probe_fault:
	mrs x7, elr_el1
	cmp x7, x5
	b.ne park
	mrs x6, esr_el1
	orr x2, x2, x3
	add x7, x7, #4
	msr elr_el1, x7
	eret
