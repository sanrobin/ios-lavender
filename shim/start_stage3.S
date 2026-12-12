/* Stage 3 boot core entry (same arm64 Image header as the Stage 2 shims). */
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
	bl stage3_main
park:
	wfe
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

/* The fake kernel image, copied to PHYS_BASE by stage3.c. */
.section .rodata
.balign 16
.global stage3_payload, stage3_payload_end
stage3_payload:
	.incbin "out/stage3/kernel.bin"
stage3_payload_end:
.balign 16
