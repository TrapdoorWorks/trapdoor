/* SPDX-License-Identifier: GPL-2.0-only
 *
 * The front of the boot package's 'monitor' item. Stock boot0 loads that item to 0x48000000 and warm-resets into
 * AArch64 there, MMU and caches off. Our BL31 is linked for SRAM A2 (0x104000): this copies it there and jumps.
 * From THEA1200Modding's pkg-monitor-stub.S, without its trials of starting stock: BL31 does that itself here.
 */
	.text
	.global _start
_start:
	/* boot0 leaves the DMA controller gated and in reset, and BL31 writing one of its registers would stall the bus:
	 * DMA_BGR_REG (0x0300170c), clock on and reset off */
	mov	x6, #0x1000
	movk	x6, #0x0300, lsl #16
	ldr	w7, [x6, #0x70c]
	orr	w7, w7, #0x10000
	orr	w7, w7, #1
	str	w7, [x6, #0x70c]
	dsb	sy
	/* boot0 starts the helper processor even with an empty scp item: stop it before BL31 starts the other cores */
	mov	x6, #0x0400
	movk	x6, #0x0700, lsl #16		/* 0x07000400 */
	ldr	w7, [x6]
	bic	w7, w7, #1
	str	w7, [x6]
	dsb	sy
	/* boot0 leaves its own data in SRAM A1, where BL31 keeps locks it does not clear: zero 0x21000 to 0x28000 */
	mov	x0, #0x1000
	movk	x0, #0x2, lsl #16
	mov	x2, #0x8000
	movk	x2, #0x2, lsl #16
2:	stp	xzr, xzr, [x0], #16
	cmp	x0, x2
	b.lo	2b
	dsb	sy
	adr	x1, payload
	mov	x0, #0x4000
	movk	x0, #0x10, lsl #16		/* 0x104000 */
	mov	x5, x0
	ldr	w2, size
1:	ldp	x3, x4, [x1], #16
	stp	x3, x4, [x0], #16
	subs	x2, x2, #16
	b.hi	1b
	dsb	sy
	ic	iallu
	dsb	sy
	isb
	br	x5
	.balign 8
size:	.word	((payload_end - payload) + 15) & ~15
	.balign 64
payload:
	.incbin	BL31_FILE
payload_end:
	.balign 16
