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
